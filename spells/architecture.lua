-- Check project include dependencies for cycles and configured module boundaries.
-- Usage: vibe cast architecture paths=src rules=.spells/architecture-rules.lua
assert(vibe, "Vibe Lua API is unavailable")
local args = vibe.args or {}
local util = dofile(vibe.spellDir .. "/lib/codebase.lua")
local paths = dofile(vibe.spellDir .. "/lib/paths.lua")
local files = util.files(args.paths or "src")
-- The rules file returns a table with modules, levels, forbid, private, strict_modules, and relaxed_sources.
local rules = {}
if args.rules then
    local loaded, value = pcall(dofile, args.rules)
    if not loaded then vibe.log.fatal(value) end
    if type(value) ~= "table" then vibe.log.fatal("rules file must return a table") end
    rules = value
end

local function normalize(path) return paths.normalize(path, false) end

local roots = {}
for path in (args.paths or "src"):gmatch("[^:]+") do
    roots[#roots + 1] = normalize(path)
end

-- Return the module a file belongs to: the first matching rules.modules prefix, or else the
-- first directory under a scanned root. Returns nil for unmapped files in strict mode.
local function module(file)
    for _, mapping in ipairs(rules.modules or {}) do
        if file:sub(1, #mapping[1]) == mapping[1] or file:find("/" .. mapping[1], 1, true) then return mapping[2] end
    end
    if rules.strict_modules then return nil end
    for _, root in ipairs(roots) do
        local rel
        if file:sub(1, #root + 1) == root .. "/" then rel = file:sub(#root + 2) end
        if not rel then
            local at = file:find("/" .. root .. "/", 1, true)
            if at then rel = file:sub(at + #root + 2) end
        end
        if rel then return rel:match("^([^/]+)/") or "_root" end
    end
    return nil
end

-- Findings are keyed by a location-independent string so allowlists survive line shifts.
local edges, findings = {}, {}
local root
if args.root then
    local pwd, pwdError = io.popen("pwd -P")
    if not pwd then vibe.log.fatal(pwdError or "Could not determine the working directory") end
    local cwd = pwd:read("*l")
    pwd:close()
    if not cwd then vibe.log.fatal("Could not determine the working directory") end
    root = normalize((args.root:sub(1, 1) == "/" and "" or cwd .. "/") .. args.root)
end

-- Make a path relative to root= so finding keys do not depend on the checkout location.
local function relative(path)
    path = normalize(path)
    if root and path:sub(1, #root + 1) == root .. "/" then return path:sub(#root + 2) end
    return path
end

local function finding(key, message) findings[key] = message end

local function sortedKeys(map)
    local keys = {}
    for key in pairs(map) do
        keys[#keys + 1] = key
    end
    table.sort(keys)
    return keys
end

-- Walk every #include the scan resolved to a project file, record module edges, and report level, forbid, and
-- private-include violations.
local projectResult = vibe.project(files, { documentation = false })
if projectResult:has_error() then vibe.log.fatal(projectResult:error()) end
local project = projectResult:value()
for _, scanned in ipairs(project:context({ categories = { "files" } }).files) do
    local file = scanned.name
    local source = module(file)
    for _, include in ipairs(scanned.includes) do
        local resolved = include.resolved
        local destination = resolved and module(resolved)
        if source and destination and source ~= destination then
            local line = include.location.start.line
            local target = include.path
            edges[source] = edges[source] or {}
            edges[source][destination] = true
            local levelSource = (rules.levels or {})[source]
            local levelDestination = (rules.levels or {})[destination]
            if
                levelSource
                and levelDestination
                and levelSource < levelDestination
                and not (rules.relaxed_sources and source:sub(1, #rules.relaxed_sources) == rules.relaxed_sources)
            then
                finding(
                    table.concat({ "level", relative(file), target }, "\t"),
                    string.format(
                        "%s:%d: %s includes %s (level %s must be above %s)",
                        file,
                        line,
                        source,
                        destination,
                        levelSource,
                        levelDestination
                    )
                )
            end
            if rules.forbid and rules.forbid[source] and rules.forbid[source][destination] then
                finding(
                    table.concat({ "forbid", relative(file), target }, "\t"),
                    string.format("%s:%d: forbidden dependency %s -> %s", file, line, source, destination)
                )
            end
            if
                rules.private
                and not (rules.relaxed_sources and source:sub(1, #rules.relaxed_sources) == rules.relaxed_sources)
                and resolved:find("/detail/", 1, true)
                and source ~= destination
            then
                finding(
                    table.concat({ "private", relative(file), target }, "\t"),
                    string.format("%s:%d: cross-module private include %s", file, line, resolved)
                )
            end
        end
    end
end
-- Find dependency cycles between modules with a depth-first search.
local state, stack, cycles = {}, {}, {}

-- State 1 means the node is on the current path; 2 means it is finished.
local function visit(node)
    state[node] = 1
    stack[#stack + 1] = node
    for _, nextNode in ipairs(sortedKeys(edges[node] or {})) do
        if state[nextNode] == 1 then
            local path = {}
            for i = #stack, 1, -1 do
                table.insert(path, 1, stack[i])
                if stack[i] == nextNode then break end
            end
            path[#path + 1] = nextNode
            cycles[table.concat(path, " -> ")] = true
        elseif not state[nextNode] then
            visit(nextNode)
        end
    end
    stack[#stack] = nil
    state[node] = 2
end

for _, node in ipairs(sortedKeys(edges)) do
    if not state[node] then visit(node) end
end
for cycle in pairs(cycles) do
    finding("cycle\t" .. cycle, "Dependency cycle: " .. cycle)
end

-- Write a snapshot of all findings, or report those missing from the allowlist.
local keys = sortedKeys(findings)
if args.snapshot then
    local written = vibe.files.write(args.snapshot, table.concat(keys, "\n") .. "\n")
    if written:has_error() then vibe.log.fatal(written:error()) end
    vibe.log.info(string.format("Saved %d architecture findings to %s", #keys, args.snapshot))
    return true
end

local allowed = {}
if args.allowlist then
    local read = vibe.files.read(args.allowlist)
    if read:has_error() then vibe.log.fatal(read:error()) end
    for key in read:value():gmatch("[^\r\n]+") do
        allowed[key] = true
    end
end

local new, resolved = 0, 0
for _, key in ipairs(keys) do
    if not allowed[key] then
        new = new + 1
        vibe.log.warn(findings[key])
    end
end

for key in pairs(allowed) do
    if not findings[key] then resolved = resolved + 1 end
end

vibe.log.info(string.format("Checked %d files; %d findings (%d new, %d resolved)", #files, #keys, new, resolved))
return new == 0
