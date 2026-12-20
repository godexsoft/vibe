-- Shared source discovery and symbol helpers for analysis spells.
local M = {}

-- Sorted C++ files under colon-separated paths.
function M.files(paths)
    local dirs = {}
    for path in paths:gmatch("[^:]+") do
        dirs[#dirs + 1] = path
    end
    assert(#dirs > 0, "paths must contain a source directory")
    local files = vibe.findFiles(dirs, { ".*\\.(h|hh|hpp|hxx|ipp|cpp|cc|cxx)$" }):value()
    assert(#files > 0, "No C++ files found")
    table.sort(files)
    return files
end

-- Qualified name; member functions are prefixed with their class.
function M.name(item, category)
    if category == "memberFunctions" then return (item.className or "") .. "::" .. (item.name or "") end
    return item.name or ""
end

-- "file:line" of the first location.
function M.location(item)
    local range = (item.locations or {})[1] or item.location or {}
    return (range.file or "<unknown>") .. ":" .. tostring((range.start or {}).line or 0)
end

-- Parse the files under paths and return them with the merged context.
function M.context(paths)
    local files = M.files(paths)
    return files, vibe.processSources(files, true):value()
end

return M
