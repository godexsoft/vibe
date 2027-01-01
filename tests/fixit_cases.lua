-- Exercise the fix-it runtime through Vibe's own cast command.
local directory = "build/fixit-cases"
local header = directory .. "/sample.hpp"
local listing = directory .. "/files.txt"
local source = directory .. "/calls.cpp"
local conflictSpell = directory .. "/conflict.lua"
local replaceSpell = directory .. "/replace.lua"
local editSpell = directory .. "/edit-ranges.lua"
local selectedSpell = directory .. "/selected.lua"

local function write(path, content)
    local result = vibe.files.write(path, content)
    assert(not result:has_error(), result:has_error() and result:error() or "write failed")
end

local function quote(text) return "'" .. text:gsub("'", "'\\''") .. "'" end

local function cast(args)
    local command = quote(vibe.args.vibe_bin) .. " cast " .. args .. " 2>&1"
    local pipe = assert(io.popen(command))
    local output = pipe:read("a")
    local ok, _, status = pipe:close()
    return output, ok == true, status
end

write(header, "int value;\r\n")
write(listing, header .. "\n")
local lintArgs = "lint checks=pragma-once files=" .. quote(listing)

local preview, ok, status = cast(lintArgs .. " fix=preview")
assert(not ok and status == 1, preview)
assert(preview:find("#pragma once", 1, true), preview)
assert(vibe.files.read(header):value() == "int value;\r\n")

local applied
applied, ok, status = cast(lintArgs .. " fix=apply")
assert(ok, applied)
assert(vibe.files.read(header):value() == "#pragma once\r\n\r\nint value;\r\n")

write(
    conflictSpell,
    [[
local file = vibe.args.target
vibe.fixits.add({ title = "first", edits = { vibe.fixits.insert(file, 0, "a") } })
vibe.fixits.add({ title = "second", edits = { vibe.fixits.insert(file, 0, "b") } })
return true
]]
)
local before = vibe.files.read(header):value()
local conflict
conflict, ok = cast("--spell " .. quote(conflictSpell) .. " target=" .. quote(header) .. " fix=apply")
assert(not ok and conflict:find("conflicting fix-its", 1, true), conflict)
assert(vibe.files.read(header):value() == before)

write(source, "void f() { old(); }\n")
write(
    replaceSpell,
    [[
local file = vibe.args.target
local project = vibe.project({ file }, { documentation = false, trees = true }):value()
local root = project:tree(file):rootNode()
local match = root:query("(call_expression) @call"):value()[1]
vibe.fixits.add({ title = "Rename call", edits = { vibe.fixits.replace(project, match.call, "fresh()") } })
return true
]]
)
local replaced
replaced, ok = cast("--spell " .. quote(replaceSpell) .. " target=" .. quote(source) .. " fix=apply")
assert(ok, replaced)
assert(vibe.files.read(source):value() == "void f() { fresh(); }\n")

write(
    editSpell,
    [[
local file = vibe.args.target
local function edit(first, last, text)
    return { file = file, startByte = first, endByte = last, text = text }
end
local mode = vibe.args.mode
if mode == "overlap" then
    vibe.fixits.add({ title = "first", edits = { edit(0, 3, "X") } })
    vibe.fixits.add({ title = "second", edits = { edit(2, 5, "Y") } })
elseif mode == "adjacent" then
    vibe.fixits.add({ title = "first", edits = { edit(0, 2, "AB") } })
    vibe.fixits.add({ title = "second", edits = { edit(2, 4, "CD") } })
elseif mode == "duplicate" then
    vibe.fixits.add({ title = "first", edits = { edit(1, 3, "XY") } })
    vibe.fixits.add({ title = "second", edits = { edit(1, 3, "XY") } })
end
return true
]]
)
local editFile = directory .. "/edits.cpp"
local command = "--spell " .. quote(editSpell) .. " target=" .. quote(editFile) .. " mode="
write(editFile, "abcdef")
local overlap
overlap, ok = cast(command .. "overlap fix=apply")
assert(not ok and overlap:find("conflicting fix-its", 1, true), overlap)
assert(vibe.files.read(editFile):value() == "abcdef")

local adjacentRun
adjacentRun, ok = cast(command .. "adjacent fix=apply")
assert(ok, adjacentRun)
assert(vibe.files.read(editFile):value() == "ABCDef")

write(editFile, "abcdef")
local duplicateRun
duplicateRun, ok = cast(command .. "duplicate fix=apply")
assert(ok, duplicateRun)
assert(vibe.files.read(editFile):value() == "aXYdef")

write(
    selectedSpell,
    [[
local file = vibe.args.target
vibe.fixits.add({ title = "first", edits = { vibe.fixits.insert(file, 0, "A") } })
vibe.fixits.add({ title = "second", edits = { vibe.fixits.insert(file, 2, "B") } })
local fixes = vibe.fixits.list()
assert(#fixes == 2 and fixes[2].title == "second")
assert(fixes[2].edits[1].startByte == 2)
vibe.fixits.apply({ fixes[2].id })
return true
]]
)
write(editFile, "abcdef")
local selectedRun
selectedRun, ok = cast("--spell " .. quote(selectedSpell) .. " target=" .. quote(editFile))
assert(ok, selectedRun)
assert(vibe.files.read(editFile):value() == "abBcdef")

local layoutFile = directory .. "/layout.cpp"
local layoutList = directory .. "/layout-files.txt"
write(layoutFile, "void f() {\n    if (ready) {\n        work();\n    }\n    next();\n}\n")
write(layoutList, layoutFile .. "\n")
local layoutRun
layoutRun, ok = cast("lint checks=code-layout files=" .. quote(layoutList) .. " fix=apply")
assert(ok, layoutRun)
assert(vibe.files.read(layoutFile):value():find("    }\n\n    next();", 1, true))

local moreLayout = directory .. "/more-layout.cpp"
write(
    moreLayout,
    "class Thing {\r\n    /** A field. */\r\n    int first;\r\n    int second;\r\n};\r\n"
        .. "int f() {\r\n    int x = 0;\r\n    for (int i = 0; i < 2; ++i) {\r\n        ++x;\r\n"
        .. "    }\r\n    ++x;\r\n    return x;\r\n}\r\n"
)
write(layoutList, moreLayout .. "\n")
local moreRun
moreRun, ok = cast("lint checks=code-layout files=" .. quote(layoutList) .. " fix=apply")
assert(ok, moreRun)
local fixed = vibe.files.read(moreLayout):value()
assert(fixed:find("int first;\r\n\r\n    int second;", 1, true))
assert(fixed:find("    }\r\n\r\n    ++x;", 1, true))
assert(fixed:find("    ++x;\r\n\r\n    return x;", 1, true))

-- Both checks want to rewrite these comments. Overlapping fixes would all be rejected, so one waits for the other.
local enumFile = directory .. "/enum.cpp"
write(
    enumFile,
    "enum class Kind {\n    /** First one. */\n    A,\n    /** Second one. */\n    B,\n    C  ///< Third one.\n};\n"
)
write(layoutList, enumFile .. "\n")
local enumRun
enumRun, ok = cast("lint checks=code-layout:doc-style files=" .. quote(layoutList) .. " fix=apply")
assert(not ok and enumRun:find("fix their doc-style findings first", 1, true), enumRun)
assert(not enumRun:find("conflicting fix-its", 1, true), enumRun)
enumRun, ok = cast("lint checks=code-layout:doc-style files=" .. quote(layoutList) .. " fix=apply")
assert(ok, enumRun)
assert(
    vibe.files.read(enumFile):value()
        == "enum class Kind {\n    A,  ///< First one.\n    B,  ///< Second one.\n    C   ///< Third one.\n};\n"
)

local docFile = directory .. "/doc-style.cpp"
write(docFile, "/** \\brief Summarize. @returns the result. */\nint answer();\n")
write(layoutList, docFile .. "\n")
local docRun
docRun, ok = cast("lint checks=doc-style files=" .. quote(layoutList) .. " fix=apply")
assert(ok, docRun)
assert(vibe.files.read(docFile):value() == "/**\n * @brief Summarize. @return the result.\n */\nint answer();\n")

write(
    docFile,
    "    /// @brief The file containing the range, or empty for in-memory sources.\n"
        .. "    /// @return The path.\n    int path();\n"
)
local tripleRun
tripleRun, ok = cast("lint checks=doc-style files=" .. quote(layoutList) .. " fix=apply")
assert(ok, tripleRun)
assert(
    vibe.files.read(docFile):value()
        == "    /**\n     * @brief The file containing the range, or empty for in-memory sources.\n"
            .. "     * @return The path.\n     */\n    int path();\n"
)

write(
    docFile,
    "    /// @brief The file containing the range, or empty for in-memory sources.\r\n"
        .. "    /// @return The path.\r\n    int path();\r\n"
)
local tripleCrlf
tripleCrlf, ok = cast("lint checks=doc-style files=" .. quote(layoutList) .. " fix=apply")
assert(ok, tripleCrlf)
assert(
    vibe.files.read(docFile):value()
        == "    /**\r\n     * @brief The file containing the range, or empty for in-memory sources.\r\n"
            .. "     * @return The path.\r\n     */\r\n    int path();\r\n"
)

local presenceFile = directory .. "/presence.cpp"
write(presenceFile, "#include <optional>\nvoid f(std::optional<int> opt) {\n    if (opt) {}\n}\n")
write(layoutList, presenceFile .. "\n")
local presenceRun
presenceRun, ok = cast("prefer-has-value files=" .. quote(layoutList) .. " fix=apply")
assert(ok, presenceRun)
assert(vibe.files.read(presenceFile):value():find("if (opt.has_value())", 1, true))

write(presenceFile, "#include <optional>\nvoid f(std::optional<int> opt) {\n    if (!opt) {}\n}\n")
presenceRun, ok = cast("lint checks=prefer-has-value files=" .. quote(layoutList) .. " fix=apply")
assert(ok, presenceRun)
assert(vibe.files.read(presenceFile):value():find("if (not opt.has_value())", 1, true))

local constructorFile = directory .. "/constructor.cpp"
write(
    constructorFile,
    "class Thing {\nprivate:\n    int first;\n    int second;\npublic:\n    Thing() : first(1), second(2) {}\n};\n"
)
write(layoutList, constructorFile .. "\n")
local constructorRun
constructorRun, ok = cast("lint checks=code-layout files=" .. quote(layoutList) .. " fix=apply")
assert(ok, constructorRun)
local constructorFixed = vibe.files.read(constructorFile):value()
assert(constructorFixed:find("class Thing {\n    int first;", 1, true), constructorFixed)
assert(constructorFixed:find("Thing()\n        : first(1)\n        , second(2)", 1, true), constructorFixed)

write(docFile, "int first; //!< First member.\nint second; /**< Second member. */\nint third; /*!< Third member. */\n")
write(layoutList, docFile .. "\n")
local memberDocRun
memberDocRun, ok = cast("lint checks=doc-style files=" .. quote(layoutList) .. " fix=apply")
assert(ok, memberDocRun)
assert(
    vibe.files.read(docFile):value()
        == "int first; ///< First member.\nint second; ///< Second member.\nint third; ///< Third member.\n"
)

write(docFile, "/** @brief A.\n  continued\n *   @param x value\n * end */\nvoid f(int x);\n")
local blockDocRun
blockDocRun, ok = cast("lint checks=doc-style files=" .. quote(layoutList) .. " fix=apply")
assert(ok, blockDocRun)
assert(
    vibe.files.read(docFile):value()
        == "/**\n * @brief A.\n *   continued\n * @param x value\n * end\n */\nvoid f(int x);\n"
)

local guardedHeader = directory .. "/guarded.hpp"
write(guardedHeader, "#ifndef GUARDED_HPP\r\n#define GUARDED_HPP\r\nint answer();\r\n#endif\r\n")
write(layoutList, guardedHeader .. "\n")
local guardedRun
guardedRun, ok = cast("lint checks=pragma-once files=" .. quote(layoutList) .. " fix=apply")
assert(ok, guardedRun)
assert(vibe.files.read(guardedHeader):value() == "#pragma once\r\n\r\nint answer();\r\n")

write(
    guardedHeader,
    "#ifndef GUARDED_HPP\r\n#define GUARDED_HPP\r\n\r\n#include <string>\r\n\r\nint answer();\r\n\r\n#endif\r\n"
)
local spacedGuardRun
spacedGuardRun, ok = cast("lint checks=pragma-once files=" .. quote(layoutList) .. " fix=apply")
assert(ok, spacedGuardRun)
assert(vibe.files.read(guardedHeader):value() == "#pragma once\r\n\r\n#include <string>\r\n\r\nint answer();\r\n")

write(guardedHeader, "#ifndef GUARDED_HPP\n#define GUARDED_HPP\n\nint answer();\n\n#endif  // GUARDED_HPP\n")
local commentedGuardRun
commentedGuardRun, ok = cast("lint checks=pragma-once files=" .. quote(layoutList) .. " fix=apply")
assert(ok, commentedGuardRun)
assert(vibe.files.read(guardedHeader):value() == "#pragma once\n\nint answer();\n")

write(guardedHeader, "#ifndef GUARDED_HPP\n#define GUARDED_HPP\n\n#endif\n")
local emptyGuardRun
emptyGuardRun, ok = cast("lint checks=pragma-once files=" .. quote(layoutList) .. " fix=apply")
assert(ok, emptyGuardRun)
assert(vibe.files.read(guardedHeader):value() == "#pragma once\n")

write(guardedHeader, "#pragma once\n\n#ifndef GUARDED_HPP\n#define GUARDED_HPP\nint answer();\n#endif\n")
local existingPragmaRun
existingPragmaRun, ok = cast("lint checks=pragma-once files=" .. quote(layoutList) .. " fix=apply")
assert(ok, existingPragmaRun)
assert(vibe.files.read(guardedHeader):value() == "#pragma once\n\nint answer();\n")

write(guardedHeader, "#ifndef GUARDED_HPP\n#define GUARDED_HPP\nint a;\n#else\nint b;\n#endif\n")
local branchedGuardRun
branchedGuardRun, ok = cast("lint checks=pragma-once files=" .. quote(layoutList) .. " fix=apply")
assert(not ok, branchedGuardRun)
local branched = vibe.files.read(guardedHeader):value()
assert(branched:find("#pragma once\n\n#ifndef GUARDED_HPP", 1, true), branched)
assert(branched:find("#else\nint b;\n#endif", 1, true), branched)

print("fix-it cases OK")
return true
