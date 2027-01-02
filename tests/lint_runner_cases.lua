-- Check the lint runner's check selection, ignore rules, and that flow checks sharing one project do not inherit each
-- other's exit calls.
local runner = assert(loadfile("spells/lib/lint_runner.lua"))("spells")
local nolint = dofile("spells/lib/nolint.lua")

local rules = nolint.parse(table.concat({
    "int a; // NOLINT because this line is intentional",
    "// NOLINTNEXTLINE(no-raw-loops, doc) reason",
    "int b;",
    "// NOLINTBEGIN(no-raw-loops)",
    "int c;",
    "// NOLINTEND(no-raw-loops)",
    "int d;",
    "auto text = \"// NOLINT\";",
    "/* // NOLINT */ int e;",
    "// NOLINT(bogus) some other check",
    "auto raw = R\"tag(// NOLINT",
    "still raw)tag\"; int f;",
    "// NOLINT() all checks",
}, "\n"))
local function suppressed(line, check) return nolint.suppressed(rules, line, check) end
assert(suppressed(1, "doc") and suppressed(1, "no-raw-loops"))
assert(suppressed(3, "doc") and suppressed(3, "no-raw-loops") and not suppressed(2, "doc"))
assert(suppressed(5, "no-raw-loops") and not suppressed(5, "doc"))
assert(not suppressed(7, "no-raw-loops") and not suppressed(8, "doc") and not suppressed(9, "doc"))
assert(not suppressed(10, "no-raw-loops"))
assert(not suppressed(11, "doc") and not suppressed(12, "doc") and suppressed(13, "doc"))

local unclosed, unclosedIssues = nolint.parse("// NOLINTBEGIN(no-raw-loops)\nint value;\n")
assert(not nolint.suppressed(unclosed, 2, "no-raw-loops"), "unclosed region must not hide findings")
assert(#unclosedIssues == 1 and unclosedIssues[1].line == 1 and unclosedIssues[1].message:find("NOLINTBEGIN"))
local extraEnd, extraEndIssues = nolint.parse("// NOLINTEND(no-raw-loops)\n")
assert(not nolint.suppressed(extraEnd, 1, "no-raw-loops"))
assert(#extraEndIssues == 1 and extraEndIssues[1].message:find("NOLINTEND"))
local nested, nestedIssues = nolint.parse(table.concat({
    "// NOLINTBEGIN(doc, no-raw-loops)",
    "// NOLINTBEGIN(code-layout)",
    "int first;",
    "// NOLINTEND(code-layout)",
    "int second;",
    "// NOLINTEND(no-raw-loops, doc)",
    "int third;",
}, "\n"))
assert(#nestedIssues == 0)
assert(nolint.suppressed(nested, 3, "doc") and nolint.suppressed(nested, 3, "code-layout"))
assert(nolint.suppressed(nested, 5, "doc") and not nolint.suppressed(nested, 5, "code-layout"))
assert(not nolint.suppressed(nested, 7, "doc"))

-- Regions may overlap: closing the older group leaves the newer group active.
local overlapping, overlappingIssues = nolint.parse(table.concat({
    "// NOLINTBEGIN(doc, code-layout)",
    "int beforeOverlap;",
    "// NOLINTBEGIN(doc, no-raw-loops)",
    "int overlap;",
    "// NOLINTEND(code-layout, doc)",
    "int afterFirstEnd;",
    "// NOLINTEND(no-raw-loops, doc)",
    "int afterBoth;",
}, "\n"))
assert(#overlappingIssues == 0)
assert(nolint.suppressed(overlapping, 2, "code-layout") and not nolint.suppressed(overlapping, 2, "no-raw-loops"))
assert(nolint.suppressed(overlapping, 4, "doc") and nolint.suppressed(overlapping, 4, "code-layout"))
assert(nolint.suppressed(overlapping, 4, "no-raw-loops"))
assert(nolint.suppressed(overlapping, 6, "doc") and nolint.suppressed(overlapping, 6, "no-raw-loops"))
assert(not nolint.suppressed(overlapping, 6, "code-layout") and not nolint.suppressed(overlapping, 8, "doc"))

local function names(selection)
    local result = {}
    for _, check in ipairs(runner.select_checks(selection)) do
        result[#result + 1] = check.name
    end
    return table.concat(result, ":")
end

local all =
    "doc:doc-coverage:no-raw-loops:no-raw-new:optional-access:pragma-once:prefer-string-view:use-after-move:bool-names:code-layout:doc-style:magic-literals:no-cout:prefer-has-value:raw-concurrency:schema-coverage:string-format"
assert(names("*") == all, names("*"))
assert(names("doc-style:code-layout") == "code-layout:doc-style", "selection keeps the registry order")
assert(names("doc:doc") == "doc", "a repeated name runs once")
assert(
    names("*:-magic-literals:-use-after-move")
        == "doc:doc-coverage:no-raw-loops:no-raw-new:optional-access:pragma-once:prefer-string-view:bool-names:code-layout:doc-style:no-cout:prefer-has-value:raw-concurrency:schema-coverage:string-format"
)

local function rejects(selection, message)
    local selected, err = runner.select_checks(selection)
    assert(not selected, ("'%s' should be rejected"):format(selection))
    assert(err:find(message, 1, true), ("'%s': unexpected error %s"):format(selection, err))
end
rejects("", "must not be empty")
local invalidType, invalidTypeError = runner.select_checks({ "doc" })
assert(not invalidType and invalidTypeError == "checks must be a string")
rejects("bogus", "Unknown check: bogus")
rejects("*:-bogus", "Unknown check: bogus")
rejects("-doc", "require leading '*'")
rejects("doc:*", "must be the first")
rejects("*:doc", "only exclusions")
rejects("doc::code-layout", "empty name")
rejects(
    "*:-optional-access:-use-after-move:-pragma-once:-no-raw-loops:-no-raw-new:-prefer-string-view:-code-layout:-bool-names:-string-format:-magic-literals:-no-cout:-raw-concurrency:-schema-coverage:-doc-style:-doc:-doc-coverage:-prefer-has-value",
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
local invalidIgnores, err = runner.active_ignores({ { paths = { "gen" }, checks = { "bogus" } } }, { "src" })
assert(not invalidIgnores and err:find("unknown check: bogus", 1, true), err)
local malformedIgnores, malformedError = runner.active_ignores({ { paths = { 42 }, checks = { "doc" } } }, { "src" })
assert(not malformedIgnores and malformedError:find("invalid path", 1, true), malformedError)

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
local loopLines = {}
for _, finding in ipairs(loopFindings) do
    loopLines[#loopLines + 1] = finding.line
end
assert(
    table.concat(loopLines, ",") == "7,9,13,22,29,36,43,45,52",
    "counted loops are reported before NOLINT filtering, repeat limits and cursors are not: "
        .. table.concat(loopLines, ",")
)
assert(runner.run({ checks = "no-raw-loops", paths = "tests/fixtures/nolint" }), "NOLINTNEXTLINE hides the finding")
assert(
    runner.run({ checks = "optional-access", paths = "tests/fixtures/nolint" }),
    "NOLINT hides the finding of a flow check"
)
assert(not runner.run({ checks = "no-raw-loops", paths = "tests/fixtures/nolint_unmatched" }))

local newFile = "tests/fixtures/lint_runner/raw_new.cpp"
local newProject = vibe.project({ newFile }, { trees = { newFile } }):value()
local newFindings = dofile("spells/lib/lint_checks/no_raw_new.lua").run({ project = newProject, targets = { newFile } })
local newLines = {}
for line in io.lines(newFile) do
    newLines[#newLines + 1] = line
end
local newFound = {}
for _, finding in ipairs(newFindings) do
    newFound[#newFound + 1] = newLines[finding.line]:sub(finding.column):match("^new %w+[%(%[]%d[%)%]]")
end
local newText = table.concat(newFound, ", ")
assert(#newFindings == 4 and newText == "new Item(1), new int[4], new Item(2), new Item(5)", "raw new: " .. newText)

local viewFile = "tests/fixtures/lint_runner/string_view_parameters.cpp"
local viewProject = vibe.project({ viewFile }, { trees = { viewFile } }):value()
local viewCheck = dofile("spells/lib/lint_checks/prefer_string_view.lua")
local viewLines = {}
for line in io.lines(viewFile) do
    viewLines[#viewLines + 1] = line
end
local viewFound = {}
for _, finding in ipairs(viewCheck.run({ project = viewProject, targets = { viewFile } })) do
    viewFound[#viewFound + 1] = viewLines[finding.line]:sub(finding.column):match("^[%w* ]-([%w]+)[ ,)]*[,)=]")
end
local viewText = table.concat(viewFound, ", ")
-- NOLINT is applied by the runner, after the check.
assert(viewText == "bad1, bad2, bad3, bad4, bad5, bad6, bad7, bad8, bad9, name", "string view: " .. viewText)

-- Findings that know their end mark exactly the code they are about.
local marked = {}
local markedList = os.tmpname()
for check, markedFile in pairs({
    ["no-raw-new"] = newFile,
    ["prefer-string-view"] = viewFile,
    ["use-after-move"] = file,
    ["optional-access"] = "tests/fixtures/optional_access/conditions.cpp",
    ["doc"] = "tests/fixtures/lint_runner/documented/api.hpp",
}) do
    vibe.findings.clear()
    local args = vibe.args
    assert(not vibe.files.write(markedList, markedFile):has_error())
    vibe.args = { files = markedList, checks = check }
    runner.run({})
    vibe.args = args
    local source = {}
    for line in io.lines(markedFile) do
        source[#source + 1] = line
    end
    for _, finding in ipairs(vibe.findings.list()) do
        assert(finding.rule == check, finding.rule)
        if finding.endLine == finding.line then
            marked[check .. " " .. source[finding.line]:sub(finding.column, finding.endColumn - 1)] = true
        end
    end
end
vibe.findings.clear()
os.remove(markedList)
for _, text in ipairs({
    "doc @param wrong Nothing",
    "no-raw-new new Item(1)",
    "optional-access obj.getDomain()",
    "prefer-string-view char const* bad1",
    "use-after-move text",
}) do
    assert(marked[text], text .. " is not marked")
end

local guardFile = "tests/fixtures/lint_runner/guard.hpp"
local guardProject = vibe.project({ guardFile }):value()
local guardCheck = dofile("spells/lib/lint_checks/pragma_once.lua")
local guardFindings = guardCheck.run({ project = guardProject, targets = { guardFile } })
assert(#guardFindings == 2 and guardFindings[1].line == 1 and guardFindings[2].line == 2)

-- Naming one file, with the rest of its directory as symbols, must find what scanning the directory finds in it.
local documented = "tests/fixtures/lint_runner/documented"
local function findings(name, arguments)
    local args, found = vibe.args, {}
    vibe.args = arguments
    vibe.findings.clear()
    local ok, problem = pcall(runner.run, { checks = "doc:doc-coverage" })
    vibe.args = args
    assert(ok, problem)
    for _, finding in ipairs(vibe.findings.list()) do
        if finding.file:match("[^/]*$") == name then
            local place = ("%d:%d: %s: "):format(finding.line, finding.column or 0, finding.rule)
            -- Messages about duplicates name the other file, and the spelling of paths may differ.
            found[#found + 1] = place .. finding.message:gsub("%S*/", "")
        end
    end
    vibe.findings.clear()
    table.sort(found)
    return table.concat(found, "\n")
end
local expected = {
    ["api.hpp"] = { "unknown @param wrong", "missing @param left", "unknown @tparam U", "unknown @param missing" },
    ["owner.hpp"] = { "22:1: doc: documentation: Duplicate documentation" },
}
local listing = os.tmpname()
for name, texts in pairs(expected) do
    local all = findings(name, { paths = documented })
    for _, text in ipairs(texts) do
        assert(all:find(text, 1, true), text .. " is not among:\n" .. all)
    end
    for _, path in ipairs({ documented .. "/" .. name, vibe.files.absolute(documented .. "/" .. name) }) do
        assert(not vibe.files.write(listing, path):has_error())
        local one = findings(name, { paths = documented, files = listing, symbols = documented })
        assert(one == all, ("%s:\n%s\n\ninstead of:\n%s"):format(path, one, all))
    end
end
os.remove(listing)

print("lint runner: selection and flow policy cases pass")
return true
