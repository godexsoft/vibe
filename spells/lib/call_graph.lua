-- Calls of a file for the call graph of html-doc: what each one resolves to, and the guards and loops around it.
--
-- `M.worker` runs under `project:parallel`, so it returns plain data. A call is identified by its position in
-- `M.calls`, because nodes cannot cross between Lua states and start bytes are not unique: in `f()()`, both calls
-- start at the same one.
local M = {}

-- Longest guard shown in full.
local maxGuardLength = 100

-- A source range identifies the function definition that owns a call. The smallest containing range handles
-- functions nested in local classes. `ranges` is sorted by `first`; `furthest` is the largest `last` so far.
function M.callerAt(ranges, byte)
    local low, high = 1, #ranges
    while low <= high do
        local middle = math.floor((low + high) / 2)
        if ranges[middle].first <= byte then
            low = middle + 1
        else
            high = middle - 1
        end
    end
    local best, width
    for index = high, 1, -1 do
        local range = ranges[index]
        if range.furthest <= byte then break end
        if byte < range.last then
            local size = range.last - range.first
            if not width or size < width then
                best, width = range.item, size
            end
        end
    end
    return best
end

-- Call expressions of a file, in source order.
function M.calls(project, file)
    local calls = {}
    for index, match in ipairs(project:query(file, "(call_expression) @call")) do
        calls[index] = match.call
    end
    return calls
end

-- Preserve context per call site: one graph edge may represent several calls with different guards.
function M.site(project, call, source)
    local flow = project:flowOf(call)
    local guards, seen = {}, {}
    for _, condition in ipairs(flow and flow:conditionsAt(call) or {}) do
        local text = condition.node:text(source):gsub("%s+", " ")
        if #text > maxGuardLength then text = text:sub(1, maxGuardLength - 3) .. "..." end
        local guard = condition.value == false and "not (" .. text .. ")" or text
        if not seen[guard] then
            guards[#guards + 1] = guard
            seen[guard] = true
        end
    end
    return {
        line = call:startPoint().row + 1,
        inLoop = flow ~= nil and #flow:loopsAround(call) > 0,
        guards = guards,
    }
end

-- Returns `{ starts, resolved }`: the start byte of each call, and `{ identityKey, site }` by call index for the
-- calls with exactly one target. Most calls have none, so the start bytes are kept apart as plain numbers.
function M.worker(project)
    return function(file)
        local starts, resolved, source = {}, {}, nil
        for index, call in ipairs(M.calls(project, file)) do
            starts[index] = call:startByte()
            local targets = project:callTargets(call)
            if not targets.ambiguous and #targets.candidates == 1 then
                source = source or project:source(file)
                resolved[index] = {
                    identityKey = targets.candidates[1].identityKey,
                    site = M.site(project, call, source),
                }
            end
        end
        return { starts = starts, resolved = resolved }
    end
end

return M
