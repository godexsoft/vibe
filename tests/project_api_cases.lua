-- Exercise project methods that the bundled spells do not call: custom type rules, added exit and assertion
-- calls, and files read on request rather than scanned.
local path = "build/project-api-case.cpp"
local empty = "build/project-api-empty.cpp"
assert(not vibe.files
    .write(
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
    )
    :has_error())
assert(not vibe.files.write(empty, ""):has_error())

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
local heldFlow = project:flowOf(find("stop();"))
project:setExitCalls({ "stop" })
project:setAssertCalls({ "check" })
assert(exits("stop();"), "an exit call ends its path")
assert(heldFlow:exits(find("stop();")), "an existing flow handle uses the new exit policy")
assert(exits("check(false);"), "an assertion of a literal false ends its path")
assert(heldFlow:exits(find("check(false);")), "an existing flow handle uses the new assertion policy")
assert(not exits("check(ok);"), "an assertion of a runtime value may return")
project:replaceFlowPolicy({}, {})
assert(not heldFlow:exits(find("stop();")), "an existing flow handle uses the replaced policy")
project:setExitCalls({ "stop" })
project:addTypeRule({ template = "lib::Wrapper", deref = "$1*" })
assert(heldFlow:exits(find("stop();")), "a type-rule change keeps existing flow handles valid")
local queryOk, queryError = pcall(function()
    heldFlow:reaching(find("stop();"), function() project:replaceFlowPolicy({}, {}) end)
end)
assert(
    not queryOk and tostring(queryError):find("cannot change", 1, true),
    "a classifier cannot invalidate its active flow: " .. tostring(queryError)
)
assert(heldFlow:exits(find("stop();")), "a rejected policy change leaves the flow usable")

local foreign = vibe.project({ path }, { documentation = false }):value():tree(path):rootNode()
local function rejectsForeign(query)
    local accepted, errorText = pcall(query)
    assert(not accepted and tostring(errorText):find("not from this project", 1, true), tostring(errorText))
end
rejectsForeign(function() project:typeOf(foreign) end)
rejectsForeign(function() heldFlow:exits(foreign) end)
rejectsForeign(function() heldFlow:order(find("stop();"), foreign) end)
rejectsForeign(function() heldFlow:latest({ foreign }) end)
rejectsForeign(function() heldFlow:latestBefore(find("stop();"), { foreign }) end)

-- Files outside the scan are read on request; an empty one still has a tree.
assert(project:tree(empty):rootNode():namedChildCount() == 0)
assert(project:source(empty) == "")
local missingOk = pcall(function() return project:source("build/project-api-missing.cpp") end)
assert(not missingOk, "a missing file is an error")

-- Names reached through using-directives. `ext::Box` is declared nowhere, so only a type rule makes it known,
-- also when the rule arrives after the name was looked up.
local header = "build/project-api-directives.hpp"
local user = "build/project-api-directives.cpp"
assert(not vibe.files
    .write(
        header,
        [[
namespace api { struct Widget { int size; }; int read(); long total; }
namespace unrelated { struct Other {}; }
]]
    )
    :has_error())
assert(not vibe.files
    .write(
        user,
        [[
using namespace unrelated;
using namespace api;
using namespace ext;
void g(Widget w, Box<Widget> box) {
    use(w.size);
    use(total);
    use(read());
    use(*box);
}
]]
    )
    :has_error())
project = vibe.project({ header, user }, { documentation = false }):value()
path, source = user, project:source(user)
assert(typeText("w.size") == "int&", typeText("w.size"))
assert(typeText("total") == "long", typeText("total"))
assert(typeText("read()") == "int", typeText("read()"))
local targets = project:callTargets(find("read()"))
assert(#targets.candidates == 1 and targets.candidates[1].qualifiedName == "::api::read")
assert(typeText("*box") == "nil", "an undeclared template without a rule has no dereference type")
project:addTypeRule({ template = "ext::Box", deref = "$1&" })
assert(typeText("*box") == "::api::Widget&", typeText("*box"))

-- An update changes the project in place; nodes and flows taken before it keep the text they came from.
local oldTotal, oldSource = find("total"), source
local oldContext = project:context()
assert(project:context() == oldContext, "an unchanged project keeps its context table")
local same = project:update({ user }):value()
assert(#same.changed == 1 and same.changed[1] == user and #same.removed == 0)
same = project:update({ user, header }):value()
assert(#same.changed == 0 and #same.removed == 0 and not same.declarationsChanged)

local edited = source:gsub("use%(total%);", "/* longer */ use(total);")
assert(not vibe.files.write(user, edited):has_error())
local update = project:update({ user }):value()
assert(#update.changed == 1 and update.changed[1] == user)
assert(not update.declarationsChanged, "a function body declares nothing for other files")
assert(project:source(user) == edited)
assert(project:context() ~= oldContext, "the context table is made anew")
assert(oldTotal:text(oldSource) == "total")
source = project:source(user)
assert(typeText("total") == "long")
assert(typeText("*box") == "::api::Widget&", "type rules stay")

assert(os.remove(header))
update = project:update({ header }):value()
assert(#update.changed == 0 and #update.removed == 1 and update.removed[1] == header)
assert(update.declarationsChanged)
assert(typeText("total") == "nil", "the variable is gone with its file")
assert(#project:files() == 1)

assert(os.remove(user))
assert(project:update({ user }):has_error(), "a project needs a file")
assert(project:source(user) == edited, "a failed update leaves the project as it was")
assert(project:update({ 42, {} }):has_error())
assert(project:save():has_error(), "files that are gone cannot be saved")

vibe.log.info("project API cases pass")
return true
