-- Run the optional-access analysis on each fixture in tests/fixtures/optional_access and compare it with the
-- fixture's `// expect: <status>...` annotations; see tests/lib/fixture_expectations.lua.
local optionalAccess = dofile("spells/lib/optional_access.lua")
local expectations = dofile("tests/lib/fixture_expectations.lua")

local fixtures = vibe.files.find({ "tests/fixtures/optional_access" }, { ".*\\.cpp$" }):value()
table.sort(fixtures)
assert(#fixtures > 0, "no optional-access fixtures found")

local totals = expectations.totals()
for _, file in ipairs(fixtures) do
    local source = vibe.files.read(file):value()
    local project = vibe.project({ targets = { file }, discover = "includes" }, { documentation = false, trees = true })
        :value()
    local actual = {}
    local options = {
        checkMacros = "PROJECT_EXPECT,PROJECT_EXPECTS,PROJECT_REQUIRE,expect,EXPECT_TRUE,ASSERT_TRUE,PROJECT_ASSERT,PROJECT_ASSERT_PARTS,assert,ASSERT,CHECK,REQUIRE",
        notEqualMacros = "EXPECT_NE,ASSERT_NE,PROJECT_EXPECT_NE",
        falseMacros = "EXPECT_FALSE,ASSERT_FALSE",
        lazyMessageMacros = "PROJECT_EXPECTS",
    }
    for _, access in ipairs(optionalAccess.checker(project, options):check(file)) do
        actual[access.line] = actual[access.line] or {}
        table.insert(actual[access.line], access.status)
    end
    expectations.compare(file, expectations.parse(source, { checked = true, unchecked = true }), actual, totals)
end

return expectations.finish("optional-access fixtures", totals)
