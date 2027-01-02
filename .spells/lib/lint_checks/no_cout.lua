-- no-cout: Vibe source uses std::format and std::print instead of cout.
local M = { name = "no-cout", scope = "file", tree = true }

function M.run(env)
    local check = dofile(env.baseDir .. "/lib/no_cout.lua")
    local findings = {}
    for _, file in ipairs(env.targets) do
        local source = env.project:source(file)
        if source:find("cout", 1, true) then
            for _, finding in ipairs(check.check(source, env.project:tree(file):rootNode())) do
                finding.file = file
                findings[#findings + 1] = finding
            end
        end
    end
    return findings
end

return M
