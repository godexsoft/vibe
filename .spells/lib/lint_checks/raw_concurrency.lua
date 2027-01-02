-- raw-concurrency: threads, futures, and execution contexts that bypass the shared stdexec context.
local M = {}
M.name = "raw-concurrency"
M.scope = "file"
M.tree = true

function M.run(env)
    local check = dofile(env.baseDir .. "/lib/raw_concurrency.lua")
    local findings = {}
    for _, file in ipairs(env.targets) do
        local source = env.project:source(file)
        if source:find("%S") then
            for _, finding in ipairs(check.check(source, env.project:tree(file):rootNode())) do
                finding.file = file
                findings[#findings + 1] = finding
            end
        end
    end
    return findings
end

return M
