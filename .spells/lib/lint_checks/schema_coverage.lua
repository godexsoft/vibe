-- schema-coverage: model members that the serializers never read. Configure schema_root=Type and
-- schema_files=a.hpp:b.cpp; without a root the check has nothing to do. A scan that leaves out the root or a
-- schema file, such as `paths=tests/fixtures/...`, skips the check rather than failing the other checks.
local M = {}
M.name = "schema-coverage"
M.documentation = true

local function resolve(project, path)
    for _, file in ipairs(project:files()) do
        if file == path or file:sub(-#path - 1) == "/" .. path then return file end
    end
end

local function skip(missing)
    vibe.message("info", "schema-coverage: " .. missing .. " is not scanned; skipping")
    return {}
end

function M.run(env)
    if not env.args.schema_root then
        vibe.message("info", "schema-coverage: no schema_root configured")
        return {}
    end
    local root = env.args.schema_root
    if not env.project:record(root:sub(1, 2) == "::" and root or "::" .. root) then return skip(root) end
    local files = {}
    for path in (env.args.schema_files or ""):gmatch("[^:]+") do
        local file = resolve(env.project, path)
        if not file then return skip(path) end
        files[#files + 1] = file
    end
    if #files == 0 then
        vibe.message("error", "schema-coverage needs schema_files")
        return false
    end
    local check = dofile(env.baseDir .. "/lib/schema_coverage.lua")
    local findings = {}
    local results, problem = check.check(env.project, { root = env.args.schema_root, files = files })
    if not results then
        vibe.message("error", problem)
        return false
    end
    for _, finding in ipairs(results) do
        if env.targetSet[finding.file] then findings[#findings + 1] = finding end
    end
    return findings
end

return M
