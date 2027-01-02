-- clang-tidy-style line and region suppressions for Vibe check names.
local M = {}

local function names(text)
    if text == nil or text:match("^%s*$") then return { ["*"] = true } end
    local result = {}
    for name in text:gmatch("[^,]+") do
        name = name:match("^%s*(.-)%s*$")
        if name == "" or not name:match("^[%w_%-]+$") then return nil end
        result[name] = true
    end
    return next(result) and result or nil
end

local function directive(comment)
    local kind, rest = comment:match("^%s*(NOLINT[A-Z]*)(.*)$")
    if
        not kind
        or rest:match("^[%w_]")
        or not ({ NOLINT = true, NOLINTNEXTLINE = true, NOLINTBEGIN = true, NOLINTEND = true })[kind]
    then
        return nil
    end
    local list
    if rest:match("^%s*%(") then
        list = rest:match("^%s*%(([^)]*)%)")
        if not list then return nil end
        list = names(list)
    else
        list = names(nil)
    end
    return kind, list
end

local function covers(list, check) return list and (list["*"] or list[check]) end

-- Find real // comments, skipping quoted text and block comments. A block comment can span lines.
local function lineComment(line, state)
    local i = 1
    while i <= #line do
        local two = line:sub(i, i + 1)
        local char = line:sub(i, i)
        if state.raw then
            local close = line:find(")" .. state.raw .. "\"", i, true)
            if close then
                i = close + #state.raw + 2
                state.raw = nil
            else
                return nil
            end
        elseif state.block then
            if two == "*/" then
                state.block = false
                i = i + 2
            else
                i = i + 1
            end
        elseif state.quote then
            if char == "\\" then
                i = i + 2
            elseif char == state.quote then
                state.quote = nil
                i = i + 1
            else
                i = i + 1
            end
        elseif two == "/*" then
            state.block = true
            i = i + 2
        elseif two == "//" then
            return line:sub(i + 2)
        elseif char == "R" and line:match("^R\"([^%s%(%)\\]*)%(", i) then
            local delimiter = line:match("^R\"([^%s%(%)\\]*)%(", i)
            state.raw = delimiter
            i = i + #delimiter + 3
        elseif char == "\"" or char == "'" then
            state.quote = char
            i = i + 1
        else
            i = i + 1
        end
    end
    -- C++ strings continue only with a trailing escape; block comments continue unconditionally.
    if state.quote and not line:match("\\%s*$") then state.quote = nil end
end

-- The checks that each line suppresses, and the directives that have no counterpart.
function M.parse(source)
    -- Nearly every file ends here. Looking for comments takes longer than most checks.
    if not source:find("NOLINT", 1, true) then return {}, {} end
    local rules, nextLine, active, issues, state = {}, {}, {}, {}, {}
    local line = 0
    for text in (source .. "\n"):gmatch("(.-)\n") do
        line = line + 1
        rules[line] = rules[line] or {}
        local comment = lineComment(text, state)
        local kind, list
        if comment then
            kind, list = directive(comment)
        end
        if kind == "NOLINTEND" and list then
            local matched = false
            for index = #active, 1, -1 do
                local region = active[index]
                local same = true
                for name in pairs(region.names) do
                    if not list[name] then same = false end
                end
                for name in pairs(list) do
                    if not region.names[name] then same = false end
                end
                if same then
                    table.remove(active, index)
                    for coveredLine = region.line + 1, line - 1 do
                        local covered = rules[coveredLine]
                        for name in pairs(region.names) do
                            covered[name] = true
                        end
                    end
                    matched = true
                    break
                end
            end
            if not matched then
                issues[#issues + 1] = { line = line, message = "NOLINTEND has no matching NOLINTBEGIN" }
            end
        end
        local covered = rules[line]
        if nextLine[line] then
            for name in pairs(nextLine[line]) do
                covered[name] = true
            end
        end
        if kind == "NOLINT" and list then
            for name in pairs(list) do
                covered[name] = true
            end
        elseif kind == "NOLINTNEXTLINE" and list then
            nextLine[line + 1] = list
        elseif kind == "NOLINTBEGIN" and list then
            active[#active + 1] = { line = line, names = list }
        end
    end
    for _, region in ipairs(active) do
        issues[#issues + 1] = { line = region.line, message = "NOLINTBEGIN has no matching NOLINTEND" }
    end
    table.sort(issues, function(a, b) return a.line < b.line end)
    return rules, issues
end

function M.suppressed(rules, line, check) return covers(rules[line], check) or false end

return M
