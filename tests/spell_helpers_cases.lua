-- Shared lexical path and qualified-name helpers used by several spells.
local paths = dofile("spells/lib/paths.lua")
local names = dofile("spells/lib/names.lua")

assert(paths.normalize("a/./b/../c") == "a/c")
assert(paths.normalize("../../a") == "../../a")
assert(paths.normalize("a/../../b") == "../b")
assert(paths.normalize("a/../../b", false) == "b")
assert(paths.normalize("/a/../../b") == "/b")
assert(paths.absolute("../b", "/a/c") == "/a/b")
assert(paths.absolute("/a/../b", "/ignored") == "/b")

local parts = names.components("::outer::Box<A::B>::run")
assert(#parts == 3 and parts[1] == "outer" and parts[2] == "Box<A::B>" and parts[3] == "run")
assert(#names.components("") == 0)
assert(names.short("outer::Box<A::B>::run") == "run")
assert(names.scope("outer::Box<A::B>::run") == "outer::Box<A::B>")

return true
