-- Compares a checker's per-line statuses with `// expect: <status>...` annotations in fixture sources.
-- A line without an annotation must hold no finding. `xfail` marks a known miss: it is counted but does
-- not fail the run, and a line that passes while marked `xfail` is a failure, so the mark gets removed.
local M = {}

-- The annotations in `source` as line -> { statuses, xfail }; `allowed` is the set of valid statuses.
function M.parse(source, allowed)
    local byLine, line = {}, 0
    for text in (source .. "\n"):gmatch("([^\n]*)\n") do
        line = line + 1
        local spec = text:match("//%s*expect:%s*([%a ]-)%s*$")
        if spec then
            local statuses, xfail = {}, false
            for word in spec:gmatch("%S+") do
                if word == "xfail" then
                    xfail = true
                else
                    assert(allowed[word], ("line %d: unknown status '%s'"):format(line, word))
                    statuses[#statuses + 1] = word
                end
            end
            byLine[line] = { statuses = statuses, xfail = xfail }
        end
    end
    return byLine
end

-- Adds the comparison of one file to `totals` ({ passes, xfails, failures }); `actual` maps line -> statuses.
function M.compare(file, expected, actual, totals)
    local lines = {}
    for line in pairs(expected) do
        lines[#lines + 1] = line
    end
    for line in pairs(actual) do
        if not expected[line] then lines[#lines + 1] = line end
    end
    table.sort(lines)
    for _, line in ipairs(lines) do
        local want = expected[line] or { statuses = {}, xfail = false }
        local got = table.concat(actual[line] or {}, " ")
        local wanted = table.concat(want.statuses, " ")
        local where = ("%s:%d"):format(file, line)
        if got == wanted then
            if want.xfail then
                totals.failures[#totals.failures + 1] = ("%s: passes now, drop its xfail (got '%s')"):format(where, got)
            else
                totals.passes = totals.passes + 1
            end
        elseif want.xfail then
            totals.xfails = totals.xfails + 1
        else
            totals.failures[#totals.failures + 1] = ("%s: expected '%s', got '%s'"):format(where, wanted, got)
        end
    end
end

function M.totals() return { passes = 0, xfails = 0, failures = {} } end

-- Prints the summary under `title` and fails the spell when any line failed.
function M.finish(title, totals)
    print(
        ("%s: %d lines pass, %d known misses, %d failures"):format(
            title,
            totals.passes,
            totals.xfails,
            #totals.failures
        )
    )
    for _, failure in ipairs(totals.failures) do
        print("  " .. failure)
    end
    assert(#totals.failures == 0, title .. " failures")
    return true
end

return M
