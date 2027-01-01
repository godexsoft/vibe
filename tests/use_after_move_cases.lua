-- Run the use-after-move analysis on each fixture in tests/fixtures/use_after_move and compare it with the
-- fixture's `// expect: moved` annotations; see tests/lib/fixture_expectations.lua. A fixture can set checker
-- options with a line `// checker-options: name=value ...`; values `true` and `false` become booleans.
local useAfterMove = dofile("spells/lib/use_after_move.lua")
local expectations = dofile("tests/lib/fixture_expectations.lua")

local fixtures = vibe.files.find({ "tests/fixtures/use_after_move" }, { ".*\\.cpp$" }):value()
table.sort(fixtures)
assert(#fixtures > 0, "no use-after-move fixtures found")

local totals = expectations.totals()
for _, file in ipairs(fixtures) do
    local source = vibe.files.read(file):value()
    local project = vibe.project({ targets = { file }, discover = "includes" }, { documentation = false, trees = true })
        :value()
    local options = { assertCalls = "assert,ASSERT,PROJECT_ASSERT,BOOST_ASSERT" }
    for spec in source:gmatch("//%s*checker%-options:%s*([^\n]*)") do
        for name, value in spec:gmatch("(%w+)=(%S+)") do
            if value == "true" then
                options[name] = true
            elseif value == "false" then
                options[name] = false
            else
                options[name] = value
            end
        end
    end
    local actual = {}
    for _, use in ipairs(useAfterMove.checker(project, options):check(file)) do
        actual[use.line] = actual[use.line] or {}
        table.insert(actual[use.line], use.status)
    end
    expectations.compare(file, expectations.parse(source, { moved = true }), actual, totals)
end

return expectations.finish("use-after-move fixtures", totals)
