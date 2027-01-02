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
local root = vibe.files.absolute(".")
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
    directory = vibe.files.absolute(directory)
    local found = vibe.files.find({ directory }, patterns)
    if found:has_error() then
        vibe.log.warn(found:error())
    else
        directories[#directories + 1] = directory
    end
end
local events = vibe.events({
    input = true,
    paths = #directories > 0 and directories or nil,
    patterns = patterns,
}):value()

-- By file: the URI, the fixes with the text they belong to, the text the project read, and the editor's text.
local open, fixes, linted, edited = {}, {}, {}, {}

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
        if not vibe.files.read(file):has_error() then listed[file] = true end
    end
    for _, file in ipairs(#directories > 0 and vibe.files.find(directories, patterns):value() or {}) do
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
        vibe.log.error(result:error())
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

local severities = { error = 1, warning = 2, note = 3 }

local function check(file)
    if not open[file] then return end
    fixes[file], linted[file] = nil, nil
    local read = vibe.files.read(file)
    if read:has_error() then return publish(file, array({})) end
    local source = read:value()
    local lines = {}
    for text in (source .. "\n"):gmatch("(.-)\n") do
        lines[#lines + 1] = text
    end
    local list = os.tmpname()
    vibe.files.write(list, file)
    local log = vibe.log
    vibe.project = sharedProject
    local failure
    local function ignore() end
    vibe.log = { debug = ignore, info = ignore, status = ignore, warn = log.warn, error = log.error }
    vibe.log.fatal = function(text)
        failure = text
        error(text, 0)
    end
    vibe.fixits.clear()
    vibe.findings.clear()
    vibe.args.files = list
    local ok, problem = pcall(dofile, lint)
    vibe.log, vibe.project = log, openProject
    os.remove(list)
    local findings = vibe.findings.list()
    vibe.findings.clear()
    linted[file] = live and live.project:source(file)
    if not ok then
        vibe.log.error(tostring(failure or problem))
        return
    end
    local diagnostics = array({})
    for _, finding in ipairs(findings) do
        if finding.file == file then
            local first = lines[finding.line] or ""
            local last = lines[finding.endLine or finding.line] or ""
            -- Without an exact place, the whole line is marked.
            local from = finding.column and finding.column - 1 or #first:match("^%s*")
            local to = finding.endColumn and finding.endColumn - 1 or #last
            diagnostics[#diagnostics + 1] = {
                source = "vibe",
                code = finding.rule,
                severity = severities[finding.severity],
                message = finding.message,
                range = {
                    start = { line = finding.line - 1, character = utf16(first:sub(1, from)) },
                    ["end"] = { line = (finding.endLine or finding.line) - 1, character = utf16(last:sub(1, to)) },
                },
            }
        end
    end
    fixes[file] = { source = source, list = vibe.fixits.list() }
    publish(file, diagnostics)
    collectgarbage()
end

local function tryCheck(file)
    local ok, problem = pcall(check, file)
    if not ok then vibe.log.error(tostring(problem)) end
end

-- A function that moves an edit of one text to the same place in another. It returns nil for an edit that touches
-- what changed between the two, such as a fix that was applied already.
local function mover(old, new)
    if old == new then
        return function(first, last) return first, last end
    end
    local shortest, before, after = math.min(#old, #new), 0, 0
    while before < shortest and old:byte(before + 1) == new:byte(before + 1) do
        before = before + 1
    end
    while after < shortest - before and old:byte(#old - after) == new:byte(#new - after) do
        after = after + 1
    end
    local shift = #new - #old

    return function(first, last)
        if last < before then return first, last end
        if first > #old - after then return first + shift, last + shift end
    end
end

-- The edits of a fix as the editor takes them, or nil when one of them has no place in its text.
local function editsFor(fix, text, move)
    local edits = array({})
    for _, edit in ipairs(fix.edits) do
        local first, last = move(edit.startByte, edit.endByte)
        if not first then return nil end
        edits[#edits + 1] = {
            newText = edit.text,
            range = { start = position(text, first), ["end"] = position(text, last) },
        }
    end
    return edits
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
    local known = fixes[file]
    if not known then return actions end
    local text = edited[file] or known.source
    local move = mover(known.source, text)
    for _, fix in ipairs(known.list) do
        local edits = editsFor(fix, text, move)
        for _, edit in ipairs(edits or {}) do
            -- A line that is inserted between two others belongs to both; the finding is often on the first.
            local first, last = edit.range.start, edit.range["end"]
            local isBetween = first.character == 0 and first.line == last.line and last.character == 0
            if first.line - (isBetween and 1 or 0) <= range["end"].line and last.line >= range.start.line then
                actions[#actions + 1] = { title = fix.title, kind = "quickfix", edit = { changes = { [uri] = edits } } }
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
                    textDocumentSync = { openClose = true, change = 1, save = true },
                    codeActionProvider = true,
                },
            },
        })
    elseif method == "textDocument/didOpen" or method == "textDocument/didSave" then
        local file = fileOf(params.textDocument.uri)
        open[file] = params.textDocument.uri
        edited[file] = params.textDocument.text or edited[file]
        touched[file] = true
        enqueue(file, true)
    elseif method == "textDocument/didChange" then
        -- Only fixes use this text. The checks wait for a save, since they read the files of the project.
        local changes = params.contentChanges
        edited[fileOf(params.textDocument.uri)] = changes[#changes].text
    elseif method == "textDocument/didClose" then
        local file = fileOf(params.textDocument.uri)
        if open[file] then publish(file, array({})) end
        open[file], fixes[file], linted[file], edited[file] = nil, nil, nil, nil
    elseif method == "textDocument/codeAction" then
        send({ id = request.id, result = codeActions(params.textDocument.uri, params.range) })
    elseif request.id and method then
        send({ id = request.id, result = Null })
    end
end

-- Take every event that is already there before linting, so that several saves need one run.
local saveAfter = tonumber(vibe.args.save_after or 30)
if not saveAfter then vibe.log.fatal("save_after must be a number of seconds") end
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
            local read = open[file] and vibe.files.read(file)
            if read and (read:has_error() or read:value() ~= linted[file]) then enqueue(file, true) end
        end
    else
        break
    end
end
if next(touched) then refresh() end
save()
return true
