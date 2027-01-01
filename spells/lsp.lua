-- Experimental language server that lints C++ files as you open and save them.
-- Usage: vibe cast lsp [paths=include:src] [checks=*:-name] [save_after=30]
-- An editor starts it in the project directory and speaks LSP over stdin and stdout. Messages go to stderr. Fixits are
-- offered as quick fixes. Files that other programs change are noticed too. After save_after seconds without an event,
-- and at the end, the scan is saved, so that the next start is fast.
local lint = vibe.spellDir .. "/lint.lua"
local escapes = { ["\""] = "\\\"", ["\\"] = "\\\\", ["\n"] = "\\n", ["\r"] = "\\r", ["\t"] = "\\t" }
local Array = {}
local function array(t) return setmetatable(t, Array) end
local Null = {}
local function encode(v)
    if v == Null then return "null" end
    if type(v) == "string" then
        return "\"" .. v:gsub("[%c\"\\]", function(c) return escapes[c] or ("\\u%04x"):format(c:byte()) end) .. "\""
    elseif type(v) ~= "table" then
        return type(v) == "number" and ("%.14g"):format(v) or tostring(v)
    end
    local out = {}
    if getmetatable(v) == Array then
        for i, item in ipairs(v) do
            out[i] = encode(item)
        end
        return "[" .. table.concat(out, ",") .. "]"
    end
    for k, item in pairs(v) do
        out[#out + 1] = encode(k) .. ":" .. encode(item)
    end
    return "{" .. table.concat(out, ",") .. "}"
end
local function send(message)
    message.jsonrpc = "2.0"
    local body = encode(message)
    io.stdout:write("Content-Length: ", #body, "\r\n\r\n", body)
    io.stdout:flush()
end
-- Splits input, which arrives in pieces of any size, into complete messages.
local input = ""
local function messagesIn(text)
    input = input .. text
    local messages = {}
    while true do
        local last, body = input:match("()\r\n\r\n()")
        if not last and #input <= 4096 then return messages end
        local header = "\r\n" .. input:sub(1, (last or 1) - 1):lower() .. "\r\n"
        local length = tonumber(header:match("\r\ncontent%-length: *(%d+)\r\n"))
        if not length then error("The input is not a message with a Content-Length header", 0) end
        if #input < body + length - 1 then return messages end
        messages[#messages + 1] = input:sub(body, body + length - 1)
        input = input:sub(body + length)
    end
end
local function pathOf(uri)
    return (uri:gsub("^file://", ""):gsub("%%(%x%x)", function(h) return string.char(tonumber(h, 16)) end))
end

-- Zero-based LSP position (UTF-16) of a zero-based byte offset.
local function utf16(text)
    local units = 0
    for c in text:gmatch("[^\128-\191]") do
        units = units + (c:byte() >= 240 and 2 or 1)
    end
    return units
end
local function position(source, byte)
    local before = source:sub(1, byte)
    local _, line = before:gsub("\n", "")
    return { line = line, character = utf16(before:match("[^\n]*$")) }
end

-- The path of a file as findings name it: relative to the working directory when it is below it.
local root = vibe.absolutePath(".")
local rootOfUris -- The editor's name for the same directory, which can differ by a symbolic link.
local function below(path, directory) return path:sub(1, #directory + 1) == directory .. "/" end
local function relative(path) return below(path, root) and path:sub(#root + 2) or path end
local function fileOf(uri)
    local path = pathOf(uri)
    return rootOfUris and below(path, rootOfUris) and path:sub(#rootOfUris + 2) or relative(path)
end

-- The files of the project. Changes in them are noticed even when the editor does not report them.
local patterns = { ".*\\.(h|hh|hpp|hxx|ipp|cpp|cc|cxx)$" }
local directories = {}
for directory in (vibe.args.paths or "src"):gmatch("[^:]+") do
    directory = vibe.absolutePath(directory)
    local found = vibe.findFiles({ directory }, patterns)
    if found:has_error() then
        vibe.message("warn", found:error())
    else
        directories[#directories + 1] = directory
    end
end
local events = vibe.events({
    input = true,
    paths = #directories > 0 and directories or nil,
    patterns = patterns,
}):value()

local open, fixes, linted = {}, {}, {} -- By file: the URI, the fixes, and the text they belong to.

-- One project serves every lint run; `refresh` keeps it up to date, and `save` makes the next start fast.
local live
local openProject = vibe.project
local function sharedProject(targets, options)
    if targets.targets then return openProject(targets, options) end
    local kind = tostring(options.documentation) .. tostring(options.distributeGroupDocs)
    if live and live.kind == kind then return live.result end
    local listed = {}
    for _, file in ipairs(targets) do
        listed[file] = true
    end
    for file in pairs(open) do
        if not vibe.readFile(file):has_error() then listed[file] = true end
    end
    for _, file in ipairs(#directories > 0 and vibe.findFiles(directories, patterns):value() or {}) do
        listed[relative(file)] = true
    end
    -- A relic is only used for the same files in the same order, whichever of them was opened first.
    local files = {}
    for file in pairs(listed) do
        files[#files + 1] = file
    end
    table.sort(files)
    local result = openProject(files, {
        documentation = options.documentation,
        distributeGroupDocs = options.distributeGroupDocs,
    })
    if not result:has_error() then live = { kind = kind, result = result, project = result:value(), isSaved = true } end
    return result
end

local waiting = {} -- Files to lint, the most urgent first.
local touched = {} -- Files the project has to read again.
local function enqueue(file, urgent)
    for i, other in ipairs(waiting) do
        if other == file then
            if not urgent then return end
            table.remove(waiting, i)
            break
        end
    end
    table.insert(waiting, urgent and 1 or #waiting + 1, file)
end

-- Bring the project up to date, and lint the open files that a changed declaration can affect.
local function refresh()
    local files = {}
    for file in pairs(touched) do
        files[#files + 1] = file
    end
    touched = {}
    if not live then return end
    live.isScanned, live.isSaved = true, false
    local result = live.project:update(files)
    if result:has_error() then
        vibe.message("error", result:error())
        live = nil
    end
    if not live or result:value().declarationsChanged then
        for file in pairs(open) do
            enqueue(file)
        end
    end
end

local function save()
    if not live or live.isSaved then return end
    -- When this fails, for example in a sandbox, trying again before the next change would not help.
    live.isSaved = true
    live.project:save()
end

local function publish(file, diagnostics)
    send({ method = "textDocument/publishDiagnostics", params = { uri = open[file], diagnostics = diagnostics } })
end

local function check(file)
    if not open[file] then return end
    fixes[file], linted[file] = {}, nil
    local read = vibe.readFile(file)
    if read:has_error() then return publish(file, array({})) end
    local source = read:value()
    local lines = {}
    for text in (source .. "\n"):gmatch("(.-)\n") do
        lines[#lines + 1] = text
    end
    local list = os.tmpname()
    vibe.writeFile(list, file)
    local message, status, fatal = vibe.message, vibe.status, vibe.fatal
    vibe.project = sharedProject
    local diagnostics, failure = array({}), nil
    local function diagnose(line, column, text)
        local content = lines[line] or ""
        local from = column and column - 1 or #content:match("^%s*")
        diagnostics[#diagnostics + 1] = {
            source = "vibe",
            severity = 2,
            message = text,
            range = {
                start = { line = line - 1, character = utf16(content:sub(1, from)) },
                ["end"] = { line = line - 1, character = utf16(content) },
            },
        }
    end
    vibe.status = function() end
    -- Some checks still report through messages.
    vibe.message = function(level, text)
        local at, line, rest = text:match("^(.-):(%d+):(.*)")
        if level ~= "warn" or at ~= file then return end
        local column, tail = rest:match("^(%d+):(.*)")
        diagnose(tonumber(line), tonumber(column), (tail or rest):match("^%s*(.*)"))
    end
    vibe.fatal = function(text)
        failure = text
        error(text, 0)
    end
    vibe.clearFixits()
    vibe.findings.clear()
    vibe.args.files = list
    local ok, problem = pcall(dofile, lint)
    vibe.message, vibe.status, vibe.fatal, vibe.project = message, status, fatal, openProject
    os.remove(list)
    local findings = vibe.findings.list()
    vibe.findings.clear()
    linted[file] = live and live.project:source(file)
    if not ok then
        message("error", tostring(failure or problem))
        return
    end
    for _, finding in ipairs(findings) do
        if finding.file == file then diagnose(finding.line, finding.column, finding.rule .. ": " .. finding.message) end
    end
    for _, fix in ipairs(vibe.fixits()) do
        local edits = array({})
        for _, edit in ipairs(fix.edits) do
            edits[#edits + 1] = {
                newText = edit.text,
                range = { start = position(source, edit.startByte), ["end"] = position(source, edit.endByte) },
            }
        end
        fixes[file][#fixes[file] + 1] = { title = fix.title, edits = edits }
    end
    publish(file, diagnostics)
    collectgarbage()
end

local function tryCheck(file)
    local ok, problem = pcall(check, file)
    if not ok then vibe.message("error", tostring(problem)) end
end

local function codeActions(uri, range)
    local file = fileOf(uri)
    for i, other in ipairs(waiting) do
        if other == file then
            -- The known fixes belong to an older text.
            table.remove(waiting, i)
            refresh()
            tryCheck(file)
            break
        end
    end
    local actions = array({})
    for _, fix in ipairs(fixes[file] or {}) do
        for _, edit in ipairs(fix.edits) do
            if edit.range.start.line <= range["end"].line and edit.range["end"].line >= range.start.line then
                actions[#actions + 1] =
                    { title = fix.title, kind = "quickfix", edit = { changes = { [uri] = fix.edits } } }
                break
            end
        end
    end
    return actions
end

local function answer(request)
    local method, params = request.method, request.params
    if method == "initialize" then
        rootOfUris = params.rootUri and pathOf(params.rootUri):gsub("/$", "")
        send({
            id = request.id,
            result = {
                capabilities = {
                    textDocumentSync = { openClose = true, change = 0, save = true },
                    codeActionProvider = true,
                },
            },
        })
    elseif method == "textDocument/didOpen" or method == "textDocument/didSave" then
        local file = fileOf(params.textDocument.uri)
        open[file] = params.textDocument.uri
        touched[file] = true
        enqueue(file, true)
    elseif method == "textDocument/didClose" then
        local file = fileOf(params.textDocument.uri)
        if open[file] then publish(file, array({})) end
        open[file], fixes[file], linted[file] = nil, nil, nil
    elseif method == "textDocument/codeAction" then
        send({ id = request.id, result = codeActions(params.textDocument.uri, params.range) })
    elseif request.id and method then
        send({ id = request.id, result = Null })
    end
end

-- Take every event that is already there before linting, so that several saves need one run.
local saveAfter = tonumber(vibe.args.save_after or 30)
if not saveAfter then vibe.fatal("save_after must be a number of seconds") end
local isRunning = true
while isRunning do
    local isScanDue = live and not live.isScanned
    local isBusy = next(touched) or #waiting > 0 or isScanDue
    local event = events:next(isBusy and 0 or live and not live.isSaved and saveAfter or nil)
    if not event then
        if next(touched) then
            refresh()
        elseif #waiting > 0 then
            tryCheck(table.remove(waiting, 1))
        elseif isScanDue then
            refresh() -- The first update is the slow one; do it before a save needs it.
        else
            save()
        end
    elseif event.kind == "input" then
        for _, message in ipairs(messagesIn(event.text)) do
            local request = vibe.decodeJson(message):value()
            if request.method == "exit" then
                isRunning = false
                break
            end
            answer(request)
        end
    elseif event.kind == "changed" then
        for _, path in ipairs(event.files) do
            local file = relative(path)
            touched[file] = true
            -- This also reports what the editor saved and what was checked since.
            local read = open[file] and vibe.readFile(file)
            if read and (read:has_error() or read:value() ~= linted[file]) then enqueue(file, true) end
        end
    else
        break
    end
end
if next(touched) then refresh() end
save()
return true
