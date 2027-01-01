-- Shared source discovery and symbol helpers for analysis spells.
local M = {}

-- Sorted C++ files under colon-separated paths.
function M.files(paths)
    local dirs = {}
    for path in paths:gmatch("[^:]+") do
        dirs[#dirs + 1] = path
    end
    if #dirs == 0 then vibe.log.fatal("paths must contain a source directory") end
    local found = vibe.files.find(dirs, { ".*\\.(h|hh|hpp|hxx|ipp|cpp|cc|cxx)$" })
    if found:has_error() then vibe.log.fatal(found:error()) end
    local files = found:value()
    if #files == 0 then vibe.log.fatal("No C++ files found") end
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
    local processed = vibe.context.process(files, true)
    if processed:has_error() then vibe.log.fatal(processed:error()) end
    return files, processed:value()
end

return M
