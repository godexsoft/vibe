-- Check the lint runner's check selection, ignore rules, and that flow checks sharing one project do not inherit each
-- other's exit calls.
local runner = assert(loadfile("spells/lib/lint_runner.lua"))("spells")

local function names(selection)
    local result = {}
    for _, check in ipairs(runner.select_checks(selection)) do
        result[#result + 1] = check.name
    end
    return table.concat(result, ":")
end

local all =
    "doc:doc-coverage:no-raw-loops:optional-access:pragma-once:use-after-move:bool-names:code-layout:doc-style:magic-literals:no-cout:prefer-has-value:raw-concurrency:schema-coverage:string-format"
assert(names("*") == all, names("*"))
assert(names("doc-style:code-layout") == "code-layout:doc-style", "selection keeps the registry order")
assert(names("doc:doc") == "doc", "a repeated name runs once")
assert(
    names("*:-magic-literals:-use-after-move")
        == "doc:doc-coverage:no-raw-loops:optional-access:pragma-once:bool-names:code-layout:doc-style:no-cout:prefer-has-value:raw-concurrency:schema-coverage:string-format"
)

local function rejects(selection, message)
    local ok, err = pcall(runner.select_checks, selection)
    assert(not ok, ("'%s' should be rejected"):format(selection))
    assert(tostring(err):find(message, 1, true), ("'%s': unexpected error %s"):format(selection, tostring(err)))
end
rejects("", "must not be empty")
rejects("bogus", "Unknown check: bogus")
rejects("*:-bogus", "Unknown check: bogus")
rejects("-doc", "require leading '*'")
rejects("doc:*", "must be the first")
rejects("*:doc", "only exclusions")
rejects("doc::code-layout", "empty name")
rejects(
    "*:-optional-access:-use-after-move:-pragma-once:-no-raw-loops:-code-layout:-bool-names:-string-format:-magic-literals:-no-cout:-raw-concurrency:-schema-coverage:-doc-style:-doc:-doc-coverage:-prefer-has-value",
    "No checks selected"
)

-- Ignore paths match whole components at any depth, from relative or absolute scan roots.
assert(runner.within("tests/fixtures/a.cpp", "tests/fixtures"))
assert(runner.within("./tests/fixtures/a.cpp", "tests/fixtures/"))
assert(runner.within("/work/repo/tests/fixtures/sub/a.cpp", "tests/fixtures"))
assert(runner.within("tests/fixtures", "tests/fixtures"))
assert(not runner.within("tests/fixtures_extra/a.cpp", "tests/fixtures"))
assert(not runner.within("tests/a.cpp", "tests/fixtures"))

local fixtures = { { paths = { "tests/fixtures" }, checks = { "*" } } }
local active = runner.active_ignores(fixtures, { "src", "tests" })
assert(#active == 1 and active[1].covers({ name = "doc" }), "a scan of tests applies the fixture rule")
assert(#runner.active_ignores(fixtures, { "tests/fixtures/optional_access" }) == 0, "naming a fixture checks it")
assert(#runner.active_ignores(fixtures, { "./tests/fixtures/" }) == 1, "naming the ignored directory keeps the rule")
local testsRule = { { paths = { "tests" }, checks = { "magic-literals" } } }
assert(#runner.active_ignores(testsRule, { "src", "tests" }) == 1, "scanning tests keeps a rule for tests")
local layoutOnly = runner.active_ignores({ { paths = { "gen" }, checks = { "code-layout" } } }, { "src" })
assert(layoutOnly[1].covers({ name = "code-layout" }) and not layoutOnly[1].covers({ name = "doc" }))
local ok, err = pcall(runner.active_ignores, { { paths = { "gen" }, checks = { "bogus" } } }, { "src" })
assert(not ok and tostring(err):find("unknown check: bogus", 1, true), tostring(err))

-- The runner builds the optional-access checker first; use-after-move must not keep its exit calls.
local file = "tests/fixtures/lint_runner/flow_policy.cpp"
local project = vibe.project({ file }, { documentation = false, trees = { file } }):value()
local optionalAccess = dofile("spells/lib/optional_access.lua")
local useAfterMove = dofile("spells/lib/use_after_move.lua")
optionalAccess.checker(project, {}):check(file)
local uses = useAfterMove.checker(project, {}):check(file)
assert(#uses == 1 and uses[1].name == "text", ("expected one use of 'text' after Throw, got %d"):format(#uses))

local loopFile = "tests/fixtures/lint_runner/raw_loops.cpp"
local loopProject = vibe.project({ loopFile }, { trees = { loopFile } }):value()
local loopCheck = dofile("spells/lib/lint_checks/no_raw_loops.lua")
local loopFindings = loopCheck.run({ project = loopProject, targets = { loopFile } })
assert(#loopFindings == 4 and loopFindings[1].line == 7, "indexed, trim, and one-based loops are reported")

local guardFile = "tests/fixtures/lint_runner/guard.hpp"
local guardProject = vibe.project({ guardFile }):value()
local guardCheck = dofile("spells/lib/lint_checks/pragma_once.lua")
local guardFindings = guardCheck.run({ project = guardProject, targets = { guardFile } })
assert(#guardFindings == 2 and guardFindings[1].line == 1 and guardFindings[2].line == 2)

print("lint runner: selection and flow policy cases pass")
return true
