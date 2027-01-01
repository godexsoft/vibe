-- Symbol locations from a parsed context, shared by symbol-jump and symbol-browser.
local M = {}

-- Context categories in listing order, with the kind each one shows.
M.categories = {
    { "namespace", "namespaces" },
    { "class", "classes" },
    { "struct", "structs" },
    { "union", "unions" },
    { "concept", "concepts" },
    { "enum", "enums" },
    { "alias", "typeAliases" },
    { "variable", "variables" },
    { "macro", "macros" },
    { "module", "modules" },
    { "function", "functions" },
    { "method", "memberFunctions" },
}

-- Keep a value on one line, as a TSV field must be.
local function oneLine(value) return (tostring(value or ""):gsub("[\t\r\n]", " ")) end

-- Scan files for collect(). It needs only names and locations, so documentation is not resolved.
function M.load(files)
    local project = vibe.project(files, { documentation = false })
    if project:has_error() then vibe.log.fatal(project:error()) end
    local categories, fields = {}, {}
    for _, category in ipairs(M.categories) do
        categories[#categories + 1] = category[2]
        fields[category[2]] = { "name", "className", "location", "locations" }
    end
    return project:value():context({ categories = categories, fields = fields })
end

-- Return { name, kind, file, line } entries, one per location, so declarations and definitions are
-- separate choices. Entries are sorted by their TSV spelling, which keeps symbol-jump's output stable.
function M.collect(context)
    local entries, seen = {}, {}

    local function add(kind, item)
        local name = item.name
        if type(name) ~= "string" or name == "" then return end
        if kind == "method" and item.className and item.className ~= "" then name = item.className .. "::" .. name end
        local locations = item.locations or (item.location and { item.location }) or {}
        for _, location in ipairs(locations) do
            if location.file and location.start and location.start.line then
                local entry =
                    { name = oneLine(name), kind = kind, file = oneLine(location.file), line = location.start.line }
                entry.tsv = table.concat({ entry.name, entry.kind, entry.file, entry.line }, "\t")
                if not seen[entry.tsv] then
                    entries[#entries + 1] = entry
                    seen[entry.tsv] = true
                end
            end
        end
    end

    for _, category in ipairs(M.categories) do
        for _, item in ipairs(context[category[2]] or {}) do
            add(category[1], item)
        end
    end
    table.sort(entries, function(a, b) return a.tsv < b.tsv end)
    return entries
end

return M
