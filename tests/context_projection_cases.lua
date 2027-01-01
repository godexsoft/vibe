local file = "samples/testproject/include/sample.hpp"
local project = vibe.project({ file }):value()
local full = project:context()
local selected = project:context({
    categories = { "functions", "classes" },
    fields = { functions = { "name", "locations" } },
})

assert(selected.functions and selected.classes)
assert(selected.variables == nil and selected.statistics == nil)
assert(#selected.functions == #full.functions)
assert(#selected.classes == #full.classes)
local inFile = project:context({
    categories = { "functions", "classes" },
    files = { file },
    fields = { functions = { "name" } },
})
assert(#inFile.functions == #full.functions and #inFile.classes == #full.classes)
local elsewhere = project:context({ categories = { "functions" }, files = { "other.cpp" } })
assert(#elsewhere.functions == 0)
for index, fn in ipairs(selected.functions) do
    assert(fn.name == full.functions[index].name)
    assert(#fn.locations == #full.functions[index].locations)
    assert(fn.returnType == nil)
end
for index, class in ipairs(selected.classes) do
    assert(class.name == full.classes[index].name)
    assert(class.locations ~= nil)
end

local again = project:context()
assert(again == full)

-- A relative file list and an absolute directory scan name the same file once.
local absolute = vibe.files.find({ "samples/testproject/include" }, { ".*/sample\\.hpp$" }):value()
assert(#absolute == 1 and absolute[1] ~= file)
local absoluteSelection = project:context({ categories = { "functions" }, files = absolute })
assert(#absoluteSelection.functions == #full.functions)
local both = vibe.project({ file, absolute[1] }):value()
assert(#both:files() == 1 and both:files()[1] == file)
print("context projection OK")
return true
