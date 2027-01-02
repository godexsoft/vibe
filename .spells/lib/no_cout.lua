-- Forbid cout identifiers in C++ source. Tree-sitter keeps strings and comments out of the match.
local M = {}

function M.check(source, root)
    local findings = {}
    local matches = root:query("(identifier) @name"):value()
    for _, match in ipairs(matches) do
        if match.name:text(source) == "cout" then
            local point = match.name:startPoint()
            findings[#findings + 1] = {
                line = point.row + 1,
                column = point.column + 1,
                endLine = match.name:endPoint().row + 1,
                endColumn = match.name:endPoint().column + 1,
                rule = "no-cout",
                message = "use std::format and std::print instead of cout",
            }
        end
    end
    return findings
end

return M
