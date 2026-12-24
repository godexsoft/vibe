-- Lexical path operations for spells; no filesystem lookup is performed.
local M = {}

-- Keep leading ".." in relative paths by default. Some callers intentionally discard it.
function M.normalize(path, preserveLeadingParent)
    local absolute = path:sub(1, 1) == "/"
    local parts = {}
    for part in path:gmatch("[^/]+") do
        if part == ".." then
            if #parts > 0 and parts[#parts] ~= ".." then
                parts[#parts] = nil
            elseif not absolute and preserveLeadingParent ~= false then
                parts[#parts + 1] = part
            end
        elseif part ~= "." then
            parts[#parts + 1] = part
        end
    end
    return (absolute and "/" or "") .. table.concat(parts, "/")
end

-- Resolve a path against base and normalize the result.
function M.absolute(path, base) return M.normalize(path:sub(1, 1) == "/" and path or base .. "/" .. path) end

return M
