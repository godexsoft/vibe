-- Find `new` expressions, whose result nothing owns until it reaches a smart pointer.
-- Placement new constructs in storage that something else owns, so it is allowed.
local M = { name = "no-raw-new", scope = "file", tree = true }

function M.run(env)
    local findings = {}
    for _, file in ipairs(env.targets) do
        local root = env.project:tree(file):rootNode()
        for _, match in ipairs(root:query("(new_expression) @new"):value()) do
            if not match.new:childByFieldName("placement") then
                local point = match.new:startPoint()
                findings[#findings + 1] = {
                    file = file,
                    line = point.row + 1,
                    column = point.column + 1,
                    endLine = match.new:endPoint().row + 1,
                    endColumn = match.new:endPoint().column + 1,
                    rule = M.name,
                    message = "use std::make_unique, std::make_shared, or a container instead of raw new",
                }
            end
        end
    end
    return findings
end

return M
