-- Exercise schema-coverage: reachability from the root, nested and template-argument types, reads through
-- locals, range-for variables, and generic lambdas, and @internal members and records.
local checker = dofile(".spells/lib/schema_coverage.lua")
local files = vibe.files.find({ "tests/fixtures/schema_coverage" }, { ".*\\.hpp$" }):value()
table.sort(files)
local schema
for _, file in ipairs(files) do
    if file:match("schema%.hpp$") then schema = file end
end
local project = vibe.project(files, { documentation = true }):value()

local function messages(root)
    local result = {}
    for _, finding in ipairs(checker.check(project, { root = root, files = { schema } })) do
        assert(finding.rule == "schema-coverage", finding.rule)
        assert(finding.file:match("model%.hpp$"), finding.file)
        result[#result + 1] = ("%d %s"):format(finding.line, finding.message)
    end
    return table.concat(result, "\n")
end

-- Leaf is reached through std::optional and a vector inside the nested Inner record. Inner::note is read only
-- by a generic lambda, which counts by name. Hidden is @internal, so neither it nor Secret behind it is checked,
-- and Unreachable is not part of the model.
local expected = table.concat({
    "11 Leaf::unread is never read by schema.hpp; expose it or document it @internal",
    "49 Root::forgotten is never read by schema.hpp; expose it or document it @internal",
}, "\n")
local found = messages("model::Root")
assert(found == expected, "unexpected findings:\n" .. found)

-- A root starting with :: is looked up as written; a nested record can be the root as well.
assert(messages("::model::Root") == expected)
local inner = messages("::model::Root::Inner")
assert(inner == "11 Leaf::unread is never read by schema.hpp; expose it or document it @internal", inner)

local missing, problem = checker.check(project, { root = "model::Missing", files = { schema } })
assert(not missing and problem:find("schema root model::Missing is not a scanned record", 1, true), problem)
return true
