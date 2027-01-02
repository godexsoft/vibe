-- Identify ordinary loops whose iteration is expressible as a range or algorithm.
-- Stateful parsing, graph/worklist traversal, and coupled cursor advancement keep their loops.
local M = { name = "no-raw-loops", scope = "file", tree = true }

local function candidate(node, source)
    local kind = node:type()
    if kind == "while_statement" then
        -- Most while loops here drive parsers, queues, parent walks, or convergence.
        -- Repeated edge trimming is a direct algorithm candidate.
        local condition = node:childByFieldName("condition")
        local text = condition and condition:text(source) or ""
        return text:find(".ends_with(", 1, true) ~= nil
            or text:find(".back() == ' '", 1, true) ~= nil
            or (
                text:find("isspace", 1, true) ~= nil
                and (text:find(".front()", 1, true) ~= nil or text:find(".back()", 1, true) ~= nil)
            )
    end
    if kind ~= "for_statement" then return false end
    local loop = node:text(source)
    local open = loop:find("%(")
    local depth, close = 0, nil
    for index = open or 1, #loop do
        local character = loop:sub(index, index)
        if character == "(" then depth = depth + 1 end
        if character == ")" then
            depth = depth - 1
            if depth == 0 then
                close = index
                break
            end
        end
    end
    local header = close and loop:sub(open + 1, close - 1)
    if not header then return false end
    local initial, condition, update = header:match("^(.-);(.-);(.*)$")
    if not initial then return false end
    -- Independent numeric iteration over a collection or fixed count is a range candidate.
    -- Coupled cursors, stream reads, search offsets, and loops with no increment stay explicit.
    -- A loop without an initializer advances a variable from outside, as in `for (; next < index; ++next)`.
    local variable, start = initial:match("([%w_]+)%s*=%s*([%w_]+)%s*$")
    if initial:match("^%s*$") then variable = condition:match("^%s*([%w_]+)%s*<") end
    if not variable or update:find(",", 1, true) then return false end
    local isFromOne = start ~= nil and start:match("^1[uUzZ]*$") ~= nil
    if not (update:match("%+%+%s*" .. variable) or update:match(variable .. "%s*%+%+")) then return false end
    local body = loop:sub(close + 1)
    if
        body:find("++" .. variable, 1, true)
        or body:find(variable .. "++", 1, true)
        or body:match("%f[%w_]" .. variable .. "%s*[%+%-*/]?=")
    then
        return false
    end
    if condition:match("^%s*" .. variable .. "%s*<%s*[%w_.]+%.size%s*%(%s*%)%s*$") then return true end
    if isFromOne and condition:match("^%s*" .. variable .. "%s*<=%s*[%w_.]+%.size%s*%(%s*%)%s*$") then return true end
    if isFromOne and condition:match("^%s*" .. variable .. "%s*<=%s*[%w_]+%s*$") then return true end
    -- A counter that the body never reads only limits how often a step repeats, which no range expresses better.
    if condition:match("^%s*" .. variable .. "%s*<%s*[%w_.]+%s*$") then
        return body:find("%f[%w_]" .. variable .. "%f[^%w_]") ~= nil
    end
    return condition:match("^%s*" .. variable .. "%s*<%s*ts_query_[%w_]+%s*%b()%s*$") ~= nil
        or condition:match("^%s*" .. variable .. "%s*<%s*[%w_.]+%.capture_count%s*$") ~= nil
end

function M.run(env)
    local findings = {}
    for _, file in ipairs(env.targets) do
        local source = env.project:source(file)
        local root = env.project:tree(file):rootNode()
        for _, match in ipairs(root:query("[(for_statement) (while_statement)] @loop"):value()) do
            local node = match.loop
            local point = node:startPoint()
            local line = point.row + 1
            if candidate(node, source) then
                findings[#findings + 1] = {
                    file = file,
                    line = line,
                    column = point.column + 1,
                    rule = M.name,
                    message = node:type() == "while_statement" and "consider a string algorithm for this trimming loop"
                        or "consider a range or algorithm for this counted loop",
                }
            end
        end
    end
    return findings
end

return M
