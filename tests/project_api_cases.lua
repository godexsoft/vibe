-- Exercise project methods that the bundled spells do not call: custom type rules, added exit and assertion
-- calls, and files read on request rather than scanned.
local path = "build/project-api-case.cpp"
local empty = "build/project-api-empty.cpp"
assert(not vibe.writeFile(
    path,
    [[
namespace lib { template <class T> struct Wrapper {}; }
struct Item { int weight; };
void stop();
void check(bool);
void f(lib::Wrapper<Item> w, bool ok) {
    use(*w);
    use(w->weight);
    use(w[0]);
    for (auto& item : w) use(item);
    use(w.get());
    use(w.size);
    stop();
    check(false);
    check(ok);
}
]]
):has_error())
assert(not vibe.writeFile(empty, ""):has_error())

local project = vibe.project({ path }, { documentation = false }):value()
local source = project:source(path)
local allCalls = project:query(path, "(call_expression) @call")
assert(#allCalls > 2)
assert(#project:query(path, "(call_expression) @call", { limit = 2 }) == 2)
assert(#project:query(path, "(call_expression) @call", { limit = 0 }) == 0)
assert(not pcall(function() project:query(path, "(call_expression) @call", { limit = -1 }) end))

-- The last named node whose text is exactly `text`.
local function find(text)
    local found
    local function visit(node)
        if node:text(source) == text then found = node end
        for child in node:eachNamedChild() do
            visit(child)
        end
    end
    visit(project:tree(path):rootNode())
    return assert(found, "no node spells " .. text)
end

local function typeText(text)
    local type = project:typeOf(find(text))
    return type and tostring(type) or "nil"
end

assert(typeText("*w") == "nil", "a record without operators or a rule has no dereference type")

project:addTypeRule({
    template = "lib::Wrapper",
    deref = "$1&",
    arrow = "$1",
    subscript = "$1&",
    element = "$1&",
    methods = { get = "$1*" },
    fields = { size = "int" },
})
local expected = {
    ["*w"] = "::Item&",
    ["w->weight"] = "int&",
    ["w[0]"] = "::Item&",
    ["item"] = "::Item&",
    ["w.get()"] = "::Item*",
    ["w.size"] = "int",
}
for text, want in pairs(expected) do
    local got = typeText(text)
    assert(got == want, ("%s: expected %s, got %s"):format(text, want, got))
end
local ok, err = pcall(function() project:addTypeRule({ deref = "$1&" }) end)
assert(not ok and tostring(err):find("template", 1, true), "a rule needs a template name: " .. tostring(err))

local function exits(statement) return project:flowOf(find(statement)):exits(find(statement)) end
assert(not exits("stop();"), "stop() returns until it is named an exit call")
assert(not exits("check(false);"), "check() returns until it is named an assertion")
project:setExitCalls({ "stop" })
project:setAssertCalls({ "check" })
assert(exits("stop();"), "an exit call ends its path")
assert(exits("check(false);"), "an assertion of a literal false ends its path")
assert(not exits("check(ok);"), "an assertion of a runtime value may return")

-- Files outside the scan are read on request; an empty one still has a tree.
assert(project:tree(empty):rootNode():namedChildCount() == 0)
assert(project:source(empty) == "")
local missingOk = pcall(function() return project:source("build/project-api-missing.cpp") end)
assert(not missingOk, "a missing file is an error")

vibe.message("info", "project API cases pass")
return true
