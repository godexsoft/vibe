-- A project:parallel module for tests/parallel_cases.lua; options.mode chooses what each call does.
local M = {}

function M.worker(project, options)
    local mode = options and options.mode
    return function(file)
        if mode == "fail" and file == options.failOn then error("boom") end
        if mode == "userdata" then return project:tree(file) end
        if mode == "nested" then return project:parallel({ module = options.module, items = { file } }) end
        if mode == "policy" then
            project:replaceFlowPolicy({ file }, {})
            return true
        end
        if mode == "nil" then return nil end
        return { file = file, size = #project:source(file), values = { 1, 2.5, true, "text" } }
    end
end

return M
