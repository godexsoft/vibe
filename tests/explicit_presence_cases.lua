local checker = dofile(".spells/lib/explicit_presence.lua")
local file = "tests/fixtures/explicit_presence/conditions.cpp"
local source = vibe.files.read(file):value()
local project = vibe.project({ file }, { documentation = false, trees = true }):value()

local expected = {}
local lineNumber = 0
local pendingSuggestion
for line in (source .. "\n"):gmatch("([^\n]*)\n") do
    lineNumber = lineNumber + 1
    local suggestion = line:match("//%s*suggest:%s*(.-)%s*$")
    if suggestion then pendingSuggestion = suggestion end
    if line:match("^%s*if%s*%(") and pendingSuggestion then
        expected[lineNumber] = pendingSuggestion
        pendingSuggestion = nil
    end
end
assert(not pendingSuggestion, "suggestion has no following if condition")

local actual = {}
for _, finding in ipairs(checker.check(project, file)) do
    assert(not actual[finding.line], ("duplicate finding on line %d"):format(finding.line))
    actual[finding.line] = finding.suggestion
end

for line, suggestion in pairs(expected) do
    assert(actual[line] == suggestion, ("line %d: expected '%s', got '%s'"):format(line, suggestion, actual[line]))
end
for line, suggestion in pairs(actual) do
    assert(expected[line], ("unexpected suggestion on line %d: %s"):format(line, suggestion))
end

print(("explicit presence: %d suggestions match"):format(#checker.check(project, file)))
return true
