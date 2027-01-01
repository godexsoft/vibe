-- Compile marked C++ examples in doc comments using compile_commands.json.
-- Usage: vibe cast check-examples paths=src compile_commands=build/compile_commands.json
assert(vibe, "Vibe Lua API is unavailable")
local args = vibe.args or {}
local paths = dofile(vibe.spellDir .. "/lib/paths.lua")

-- Quote a value for the POSIX shell.
local function quote(s) return "'" .. tostring(s):gsub("'", "'\\''") .. "'" end

local function trim(s) return s:match("^%s*(.-)%s*$") end

local pwd, pwdError = io.popen("pwd -P")
if not pwd then vibe.log.fatal(pwdError or "Could not determine the working directory") end
local root = pwd:read("*l")
pwd:close()
if not root then vibe.log.fatal("Could not determine the working directory") end

-- Make path absolute against base (default: the working directory) and drop "." and ".." segments.
local function absolute(path, base)
    local resolved = paths.absolute(path, base or root)
    return resolved:sub(1, 1) == "/" and resolved or "/" .. resolved
end

-- Load the compilation database; only C++ translation units are useful compiler templates.
local databaseResult = vibe.cpp.compilationDatabase(args.compile_commands)
if databaseResult:has_error() then vibe.log.fatal(databaseResult:error()) end
local database = databaseResult:value()
local entries = {}
for _, entry in ipairs(database) do
    local source = entry.file
    if source:match("%.cpp$") or source:match("%.cc$") or source:match("%.cxx$") then
        entries[#entries + 1] = {
            file = source,
            directory = entry.directory,
            argv = entry.arguments,
        }
    end
end
if #entries == 0 then vibe.log.fatal("Compilation database has no C++ compiler commands") end

-- paths may name files as well as directories.
local inputs = {}
local files = {}
for path in (args.paths or "src"):gmatch("[^:]+") do
    local isFile = os.execute("test -f " .. quote(path))
    if isFile == true or isFile == 0 then
        files[#files + 1] = absolute(path)
    else
        inputs[#inputs + 1] = path
    end
end
if #inputs + #files == 0 then vibe.log.fatal("paths must name a source directory or file") end
if #inputs > 0 then
    local found = vibe.files.find(inputs, { ".*\\.(h|hh|hpp|hxx|ipp|cpp|cc|cxx)$" })
    if found:has_error() then vibe.log.fatal(found:error()) end
    for _, file in ipairs(found:value()) do
        files[#files + 1] = file
    end
end
table.sort(files)
local processed = vibe.context.process(files)
if processed:has_error() then vibe.log.fatal(processed:error()) end
local context = processed:value()

-- Start from an empty set of generated examples.
local output = absolute(args.output or "output/examples")
local created = os.execute("mkdir -p " .. quote(output))
if created ~= true and created ~= 0 then vibe.log.fatal("Could not create output directory: " .. output) end
local listing = io.popen("ls -1 " .. quote(output))
if listing then
    for name in listing:lines() do
        if name:match("^example_%d+%.cpp$") or name:match("^example_%d+%.o$") then
            local removed, message = os.remove(output .. "/" .. name)
            if not removed then vibe.log.fatal(message or "Could not remove " .. output .. "/" .. name) end
        end
    end
    listing:close()
end

-- Pick the compile command for source: its own entry, else the one sharing the longest directory prefix.
local function selectCommand(source)
    source = absolute(source)
    local best, bestScore
    for _, entry in ipairs(entries) do
        if entry.file == source then return entry end
        local left, right = {}, {}
        for part in source:match("^(.*)/[^/]+$"):gmatch("[^/]+") do
            left[#left + 1] = part
        end
        for part in entry.file:match("^(.*)/[^/]+$"):gmatch("[^/]+") do
            right[#right + 1] = part
        end
        local common = 0
        while left[common + 1] and left[common + 1] == right[common + 1] do
            common = common + 1
        end
        local score = common + (source:match("^(.*)/[^/]+$") == entry.file:match("^(.*)/[^/]+$") and 10000 or 0)
        if not bestScore or score > bestScore then
            best, bestScore = entry, score
        end
    end
    return best
end

-- Reuse the entry's flags, dropping its input, output, and dependency-file options, to compile generated.
local function compilerArgv(entry, generated)
    local result, argv, i = {}, entry.argv, 1
    while i <= #argv do
        local arg = argv[i]
        if arg == "-o" or arg == "-MF" or arg == "-MT" or arg == "-MQ" or arg == "-include-pch" then
            i = i + 2
        elseif
            arg == "-c"
            or arg == "-MD"
            or arg == "-MMD"
            or arg == "-MP"
            or arg:match("^%-o.+")
            or arg:match("^%-MF.+")
            or arg:match("^%-MT.+")
            or arg:match("^%-MQ.+")
        then
            i = i + 1
        elseif arg:sub(1, 1) ~= "-" and absolute(arg, entry.directory) == entry.file then
            i = i + 1
        else
            result[#result + 1], i = arg, i + 1
        end
    end
    for _, arg in ipairs({ "-x", "c++", "-c", generated, "-o", (generated:gsub("%.cpp$", ".o")) }) do
        result[#result + 1] = arg
    end
    return result
end

-- Build a translation unit that includes the documented file and runs the example inside main(). #line points
-- compiler errors back at the doc comment. Examples with their own main() are used as written.
local function generatedSource(source, line, code)
    local name = absolute(source):gsub("\\", "\\\\"):gsub("\"", "\\\"")
    local prefix = "#define main vibe_original_main\n#include \"" .. name .. "\"\n#undef main\n"
    local location = "#line " .. line .. " \"" .. name .. "\"\n"
    if code:match("%f[%a]main%s*%b()%s*%{") then return prefix .. location .. code end
    local includes, body = {}, {}
    for row in (code .. "\n"):gmatch("(.-)\n") do
        local target = row:match("^%s*#%s*include%f[%A]") and includes or body
        target[#target + 1] = row
    end
    return prefix
        .. table.concat(includes, "\n")
        .. "\nint main() {\n"
        .. location
        .. table.concat(body, "\n")
        .. "\nreturn 0;\n}\n"
end

local total, failed, skipped = 0, 0, 0

-- Compile one example. Without all=true, only blocks whose first line is "// vibe: compile" are checked.
local function checkExample(source, line, code)
    local rows, marker = {}, nil
    local index = 0
    for row in (code .. "\n"):gmatch("(.-)\n") do
        index = index + 1
        if marker == nil and trim(row) ~= "" then
            marker = trim(row):lower() == "// vibe: compile"
            if marker then
                line = line + index + 1
                goto continue
            end
        end
        rows[#rows + 1] = row
        ::continue::
    end
    if marker ~= true and args.all ~= "true" then
        skipped = skipped + 1
        return
    end
    total = total + 1
    local generated = string.format("%s/example_%04d.cpp", output, total)
    local written = vibe.files.write(generated, generatedSource(source, line, table.concat(rows, "\n")))
    if written:has_error() then
        failed = failed + 1
        vibe.log.error(written:error())
        return
    end
    local entry = selectCommand(source)
    local argv = compilerArgv(entry, generated)
    for i, arg in ipairs(argv) do
        argv[i] = quote(arg)
    end
    local pipe, message = io.popen("cd " .. quote(entry.directory) .. " && " .. table.concat(argv, " ") .. " 2>&1")
    if not pipe then
        failed = failed + 1
        vibe.log.error(message or "Could not start compiler for " .. source)
        return
    end
    local diagnostics = pipe:read("*a")
    local ok = pipe:close()
    if ok then
        vibe.log.info(string.format("PASS %s:%d", source, line))
    else
        failed = failed + 1
        vibe.log.warn(string.format("FAIL %s:%d (%s)\n%s", source, line, generated, diagnostics))
    end
end

-- Code blocks can be reached from several entities; check each once, in source order.
local blocks, seenTables, seenBlocks = {}, {}, {}

-- Walk the whole context and gather every documentation code block.
local function collect(value)
    if type(value) ~= "table" or seenTables[value] then return end
    seenTables[value] = true
    for _, block in ipairs(value.codeBlocks or {}) do
        local location = block.location or {}
        if location.file and location.start then
            local key = location.file .. ":" .. location.start.byte
            if not seenBlocks[key] then
                seenBlocks[key] = true
                blocks[#blocks + 1] = block
            end
        end
    end
    for _, child in pairs(value) do
        collect(child)
    end
end

collect(context)
table.sort(blocks, function(a, b)
    if a.location.file ~= b.location.file then return a.location.file < b.location.file end
    return a.location.start.byte < b.location.start.byte
end)
for _, block in ipairs(blocks) do
    checkExample(block.location.file, block.location.start.line, block.code)
end
vibe.log.info(
    string.format("Checked %d C++ example(s); %d failed; %d unmarked block(s) skipped", total, failed, skipped)
)
return failed == 0
