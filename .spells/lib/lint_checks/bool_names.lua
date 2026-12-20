-- bool-names: functions returning bool should read like questions.
local M = {}
M.name = "bool-names"

function M.run(env)
    local check = dofile(env.baseDir .. "/lib/bool_names.lua")
    local prefixes = {}
    for prefix in (env.args.bool_prefixes or ""):gmatch("[^,]+") do
        prefixes[#prefixes + 1] = prefix
    end
    local findings = {}
    for _, finding in ipairs(check.check(env.project:context(), prefixes)) do
        if env.targetSet[finding.file] then findings[#findings + 1] = finding end
    end
    return findings
end

return M
