-- string-format: string concatenation chains and streams that should use std::format.
local M = {}
M.name = "string-format"
M.scope = "declarations"
M.tree = true

function M.run(env)
    local check = dofile(env.baseDir .. "/lib/string_format.lua")
    local findings = {}
    for _, file in ipairs(env.targets) do
        local source = env.project:source(file)
        if source:find("%S") then
            for _, finding in ipairs(check.check(source, env.project:tree(file):rootNode(), env.project)) do
                finding.file = file
                findings[#findings + 1] = finding
            end
        end
    end
    return findings
end

return M
