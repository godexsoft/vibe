-- Check which files the lint runner has to check, and which ones it remembers as clean afterwards.
local cleanFiles = dofile("spells/lib/clean_files.lua")
local code = { "spells/lib/lint_checks" }

assert(not cleanFiles.problem({ name = "any" }) and not cleanFiles.problem({ name = "any", scope = "file" }))
assert(cleanFiles.problem({ name = "any", scope = "files" }):find("any: scope must be", 1, true))
assert(cleanFiles.allowed({ checks = "doc", fix = "apply" }))
assert(not cleanFiles.allowed({ clean = "check" }), "clean=check checks every file")
assert(not cleanFiles.allowed({ report = "out.tsv" }), "a report also lists clean files")

-- A project that only knows a.cpp as clean, and keeps what it is told to remember.
local remembered
local project = {
    findUnchecked = function(_, requests)
        local result = {}
        for index, request in ipairs(requests) do
            result[index] = {}
            for _, file in ipairs(request.files) do
                if file ~= "a.cpp" then table.insert(result[index], file) end
            end
        end
        return result
    end,
    rememberClean = function(_, requests)
        remembered = requests
        return { has_error = function() return false end }
    end,
}
local files = { "a.cpp", "b.cpp", "c.cpp" }

local record = cleanFiles.new(project, code)
local text = record.add("text", "file", files, { limit = 1, files = "list.txt" })
local types = record.add("types", "declarations", files, {})
local whole = record.add("whole", nil, files, {})
record.select()
assert(table.concat(text.unchecked, " ") == "b.cpp c.cpp" and table.concat(types.unchecked, " ") == "b.cpp c.cpp")
assert(table.concat(whole.unchecked, " ") == "a.cpp b.cpp c.cpp", "without a scope, every file is checked")
assert(record.count() == 2)

text.dirty["c.cpp"] = true
whole.dirty["b.cpp"] = true
record.save()
assert(#remembered == 2, "a check without a scope is not remembered")
assert(table.concat(remembered[1].files, " ") == "a.cpp b.cpp" and not remembered[1].declarations)
assert(table.concat(remembered[2].files, " ") == "a.cpp b.cpp c.cpp" and remembered[2].declarations)

-- A finding in another file than the checked ones would be lost if the checked ones counted as clean.
types.dirty["other.hpp"] = true
text.failed = true
record.save()
assert(#remembered == 1 and table.concat(remembered[1].files, " ") == "a.cpp", "only what was known stays")

-- Settings and code identify a check, but not the options that select files.
local function identity(name, settings, directories)
    local entry = cleanFiles.new(project, directories or code).add(name, "file", files, settings)
    return entry.request.check
end
assert(identity("text", { limit = 1 }) == identity("text", { limit = 1, files = "list.txt", checks = "*" }))
assert(identity("text", { limit = 1 }) ~= identity("text", { limit = 2 }))
assert(identity("text", {}) ~= identity("other", {}))
assert(identity("text", {}) ~= identity("text", {}, { "spells/lib" }))
assert(identity("text", {}) == identity("text", {}, { code[1], "missing" }), "a project may have no spells")

-- A project without relics checks everything and remembers nothing.
remembered = nil
project.findUnchecked = function() return nil end
record = cleanFiles.new(project, code)
text = record.add("text", "file", files, {})
record.select()
record.save()
assert(#text.unchecked == 3 and record.count() == nil and remembered == nil)

print("clean files: selection and memory cases pass")
return true
