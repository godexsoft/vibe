-- Qualified C++ names: their scopes, last components, and display forms without a root namespace.
local M = {}

-- Position of the last :: outside template arguments, or nil when the name has no scope.
function M.last_scope_separator(name)
    if not name then return nil end
    local depth, last = 0, nil
    for index = 1, #name - 1 do
        local char = name:sub(index, index)
        if char == "<" then
            depth = depth + 1
        elseif char == ">" and depth > 0 then
            depth = depth - 1
        elseif char == ":" and name:sub(index + 1, index + 1) == ":" and depth == 0 then
            last = index
        end
    end
    return last
end

-- The enclosing scope of a qualified name, or nil at the top level.
function M.scope(name)
    local separator = M.last_scope_separator(name)
    return separator and name:sub(1, separator - 1) or nil
end

-- The last component of a qualified name, ignoring :: inside template arguments.
function M.short(name)
    local separator = M.last_scope_separator(name)
    return separator and name:sub(separator + 2) or name
end

-- A root namespace argument in canonical form: "::outer::inner", or "" for none.
function M.root(value)
    if value ~= "" and value:sub(1, 2) ~= "::" then value = "::" .. value end
    return (value:gsub("::$", ""))
end

-- A function that drops root from every qualified name in a string, such as a signature.
-- The root itself shows as its last component; an empty root changes nothing.
function M.displayer(root)
    return function(name)
        if root == "" or type(name) ~= "string" then return name end
        if name == root then return name:match("[^:]+$") or name end
        local prefix = root .. "::"
        local result, cursor = {}, 1
        while true do
            local start = name:find(prefix, cursor, true)
            if not start then break end
            local previous = start > 1 and name:sub(start - 1, start - 1) or ""
            if previous == "" or not previous:match("[%w_:]") then
                result[#result + 1] = name:sub(cursor, start - 1)
                cursor = start + #prefix
            else
                result[#result + 1] = name:sub(cursor, start + #prefix - 1)
                cursor = start + #prefix
            end
        end
        result[#result + 1] = name:sub(cursor)
        return table.concat(result)
    end
end

return M
