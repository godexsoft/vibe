-- Write compact, source-linked context for coding agents.
-- Example: vibe cast llm-doc paths=src root=. output=output/llm
assert(vibe, "Vibe Lua API is unavailable")

local args = vibe.args or {}
local inputs = args.paths or "src"
local root = args.root or "."
local output = args.output or "output/llm"
local rootNamespace = args.root_namespace or ""
if rootNamespace ~= "" and rootNamespace:sub(1, 2) ~= "::" then rootNamespace = "::" .. rootNamespace end
rootNamespace = rootNamespace:gsub("::$", "")
local templateDir = vibe.spellDir .. "/templates/llm_context/"
local signatures = dofile(vibe.spellDir .. "/lib/signatures.lua")
local paths = dofile(vibe.spellDir .. "/lib/paths.lua")
local directories = {}
for directory in inputs:gmatch("[^:]+") do
    directories[#directories + 1] = directory
end
if #directories == 0 then vibe.log.fatal("paths has no directories") end

local function check(result)
    if result:has_error() then error(result:error()) end
end

local cwd = os.getenv("PWD") or "."

local function absolute(path) return paths.absolute(path, cwd) end

local rootAbsolute = absolute(root)
local excludedMarkdown = {}
do
    local settingsPath = root .. "/.spells/doc-settings.lua"
    local settingsFile, settingsError = loadfile(settingsPath)
    if not settingsFile and not vibe.files.read(settingsPath):has_error() then vibe.log.fatal(settingsError) end
    local settings = settingsFile and settingsFile() or {}
    if type(settings) ~= "table" then vibe.log.fatal(".spells/doc-settings.lua must return a table") end
    if settings.exclude_markdown ~= nil and type(settings.exclude_markdown) ~= "table" then
        vibe.log.fatal(".spells/doc-settings.lua exclude_markdown must be a list")
    end
    for _, path in ipairs(settings.exclude_markdown or {}) do
        if type(path) ~= "string" then
            vibe.log.fatal(".spells/doc-settings.lua exclude_markdown must contain paths")
        end
    end
    local configuredExclusions = args.exclude_markdown ~= nil and args.exclude_markdown
        or table.concat(settings.exclude_markdown or {}, ":")
    for path in configuredExclusions:gmatch("[^:]+") do
        excludedMarkdown[#excludedMarkdown + 1] = path:gsub("/$", "")
    end
end

local function markdownExcluded(path)
    for _, excluded in ipairs(excludedMarkdown) do
        if path == excluded or path:sub(1, #excluded + 1) == excluded .. "/" then return true end
    end
    return false
end

-- Path relative to root=, or absolute when outside it.
local function relative(path)
    local full = absolute(path)
    if full == rootAbsolute then return "." end
    if full:sub(1, #rootAbsolute + 1) == rootAbsolute .. "/" then return full:sub(#rootAbsolute + 2) end
    return full
end

local function trim(text) return (text or ""):gsub("^%s+", ""):gsub("%s+$", "") end

-- Trim documentation text and collapse runs of blank lines.
local function prose(text)
    local unified = (text or ""):gsub("\r\n", "\n"):gsub("[ \t]+\n", "\n"):gsub("\n\n\n+", "\n\n")
    return trim(unified)
end

local function oneLine(text) return trim((text or ""):gsub("[%s\t\r\n]+", " ")) end

-- Drop root_namespace from a qualified name for display.
local function display(name)
    if rootNamespace == "" then return name end
    if name == rootNamespace then return name:match("[^:]+$") or name end
    local prefix = rootNamespace .. "::"
    return name:sub(1, #prefix) == prefix and name:sub(#prefix + 1) or name
end

-- Prefer a header location, where the declaration and its documentation usually live.
local function location(item)
    local candidates = item.locations or (item.location and { item.location }) or {}
    local first = candidates[1]
    local headers = { h = true, hh = true, hpp = true, hxx = true, ipp = true }
    for _, candidate in ipairs(candidates) do
        if candidate.file and headers[candidate.file:match("%.([^./]+)$")] then return candidate end
    end
    return first
end

local function line(range) return range and range.start and range.start.line or 1 end

-- Parse the sources plus project Markdown, skipping generated, build, hidden, and configured directories.
local found = vibe.files.find(directories, { ".*\\.(h|hh|hpp|hxx|ipp|c|cc|cpp|cxx)$" })
if found:has_error() then vibe.log.fatal(found:error()) end
local files = found:value()
local markdownResult = vibe.files.find({ root }, { ".*\\.(md|markdown)$" })
if markdownResult:has_error() then vibe.log.fatal(markdownResult:error()) end
local markdown = markdownResult:value()
local seen = {}
local inputsList = {}
for _, path in ipairs(files) do
    local key = absolute(path)
    if not seen[key] then
        seen[key] = true
        inputsList[#inputsList + 1] = path
    end
end
for _, path in ipairs(markdown) do
    local key = absolute(path)
    local projectPath = relative(path)
    if
        not seen[key]
        and not projectPath:match("^output/")
        and not projectPath:match("^build[^/]*/")
        and not projectPath:match("^%.[^/]*/")
        and not markdownExcluded(projectPath)
    then
        seen[key] = true
        inputsList[#inputsList + 1] = path
    end
end
table.sort(inputsList)
if #inputsList == 0 then vibe.log.fatal("No source files found") end
vibe.log.status("LLM context", string.format("Loading %d files", #inputsList))
local processed = vibe.context.process(inputsList, true)
if processed:has_error() then vibe.log.fatal(processed:error()) end
local context = processed:value()
vibe.log.status("LLM context", "Building shards")

-- One row per source file; each row collects the entities declared in it.
local fileRows, fileByAbsolute = {}, {}
for _, path in ipairs(files) do
    local key = absolute(path)
    if not fileByAbsolute[key] then
        local row = { path = relative(path), entities = {}, source = path }
        fileRows[#fileRows + 1] = row
        fileByAbsolute[key] = row
    end
end
table.sort(fileRows, function(a, b) return a.path < b.path end)
for index, row in ipairs(fileRows) do
    row.index = index
end

-- One-line declaration of any entity kind.
local function signature(kind, item) return signatures.signature(kind, item, relative) end

-- One row per entity for catalog.tsv.
local catalog = {}

-- Turn a context item into a shard entity and a catalog row. Items located outside the scanned files are skipped.
local function add(kind, item)
    local at = location(item)
    if not at or not at.file then return end
    local row = fileByAbsolute[absolute(at.file)]
    if not row then return end
    local doc = item.hasDocumentation and item.documentation or {}
    local fullName = item.name ~= "" and item.name or "(anonymous)"
    if kind == "file" then fullName = relative(fullName) end
    if kind == "method" and item.className ~= "" then fullName = item.className .. "::" .. fullName end
    fullName = oneLine(fullName)
    local declaration = oneLine(signature(kind, item))
    if #declaration > 600 then declaration = declaration:sub(1, 570) .. "… [see source]" end
    local entity = {
        kind = kind,
        name = display(fullName),
        fullName = fullName,
        line = line(at),
        signature = declaration,
        brief = prose(doc.brief),
        description = prose(doc.description),
        access = item.access or "",
        params = {},
        tparams = {},
        tags = {},
        extras = {},
        otherLocations = {},
    }
    if kind == "function" or kind == "method" then
        local primary = absolute(at.file) .. ":" .. entity.line
        local seenLocations = { [primary] = true }
        for _, occurrence in ipairs(item.locations or {}) do
            if occurrence.file then
                local other = absolute(occurrence.file) .. ":" .. line(occurrence)
                if not seenLocations[other] then
                    entity.otherLocations[#entity.otherLocations + 1] = relative(occurrence.file)
                        .. ":"
                        .. line(occurrence)
                    seenLocations[other] = true
                end
            end
        end
    end
    for _, param in ipairs(doc.parameters or {}) do
        entity.params[#entity.params + 1] = { name = param.name, text = oneLine(param.description) }
    end
    for _, param in ipairs(doc.templateParameters or {}) do
        entity.tparams[#entity.tparams + 1] = { name = param.name, text = oneLine(param.description) }
    end
    for _, tag in ipairs(doc.tags or {}) do
        if tag.description ~= "" or tag.kind == "throws" then
            entity.tags[#entity.tags + 1] = {
                name = tag.kind .. (tag.name ~= "" and " " .. tag.name or ""),
                text = oneLine(tag.description),
            }
        end
    end
    if item.isAbstract then entity.extras[#entity.extras + 1] = "abstract" end
    if item.access and item.access ~= "" and item.access ~= "public" then
        entity.extras[#entity.extras + 1] = item.access
    end
    if kind == "method" then
        for _, flag in ipairs({ "isStatic", "isVirtual", "isOverride" }) do
            if item[flag] then entity.extras[#entity.extras + 1] = flag:sub(3):lower() end
        end
    end
    if kind == "enum" then
        for _, entry in ipairs(item.enumerators or {}) do
            local entryDoc = entry.hasDocumentation and entry.documentation or {}
            entity.extras[#entity.extras + 1] = entry.name
                .. (entry.initializer ~= "" and "=" .. entry.initializer or "")
                .. (entryDoc.brief and " — " .. oneLine(entryDoc.brief) or "")
        end
    end
    row.entities[#row.entities + 1] = entity
    catalog[#catalog + 1] = {
        kind = kind,
        name = entity.fullName,
        signature = entity.signature,
        path = row.path,
        line = entity.line,
        entity = entity,
        brief = oneLine(entity.brief),
    }
end

-- Collect every kind of entity; files only when they carry documentation.
for _, category in ipairs({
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
    { "file", "files" },
}) do
    for _, item in ipairs(context[category[2]] or {}) do
        if category[1] ~= "file" or item.hasDocumentation then add(category[1], item) end
    end
end
-- Split each file's entities, in source order, into shards of about 12 KB.
for _, row in ipairs(fileRows) do
    table.sort(
        row.entities,
        function(a, b) return a.line == b.line and (a.kind .. a.name) < (b.kind .. b.name) or a.line < b.line end
    )
    row.chunks = {}
    local chunk, size = {}, 0

    -- Close the current chunk.
    local function finishChunk()
        if #chunk > 0 then row.chunks[#row.chunks + 1] = chunk end
        chunk, size = {}, 0
    end

    for _, entity in ipairs(row.entities) do
        local estimate = #entity.name + #entity.signature + #entity.brief + #entity.description + 120
        for _, entry in ipairs(entity.params) do
            estimate = estimate + #entry.name + #entry.text + 12
        end
        for _, entry in ipairs(entity.tparams) do
            estimate = estimate + #entry.name + #entry.text + 12
        end
        for _, entry in ipairs(entity.tags) do
            estimate = estimate + #entry.name + #entry.text + 12
        end
        for _, extra in ipairs(entity.extras) do
            estimate = estimate + #extra + 4
        end
        if size + estimate > 12000 then finishChunk() end
        chunk[#chunk + 1] = entity
        size = size + estimate
    end
    finishChunk()
    local paths = {}
    for index, entities in ipairs(row.chunks) do
        local path = string.format("files/%04d-%02d.md", row.index, index)
        paths[#paths + 1] = path
        for _, entity in ipairs(entities) do
            entity.shard = path
        end
    end
    row.shard = #paths > 0 and table.concat(paths, ",") or "-"
end

for _, entry in ipairs(catalog) do
    entry.shard = entry.entity.shard
    entry.entity = nil
end
table.sort(
    catalog,
    function(a, b)
        return a.name == b.name and (a.path .. a.line .. a.signature) < (b.path .. b.line .. b.signature)
            or a.name < b.name
    end
)

-- map.md lists the largest directories and namespaces up to two levels deep.
local directoryCounts = {}
for _, row in ipairs(fileRows) do
    local directory = row.path:match("^([^/]+/[^/]+)/") or row.path:match("^([^/]+)/") or "."
    directoryCounts[directory] = (directoryCounts[directory] or 0) + 1
end
local directoryMap = {}
for path, count in pairs(directoryCounts) do
    directoryMap[#directoryMap + 1] = { path = path, count = count }
end
table.sort(directoryMap, function(a, b) return a.count == b.count and a.path < b.path or a.count > b.count end)
local namespaceMap = {}
for _, entry in ipairs(catalog) do
    if entry.kind == "namespace" then
        local depth = 0
        for _ in entry.name:gmatch("::") do
            depth = depth + 1
        end
        if depth <= 2 then
            local brief = entry.brief
            if #brief > 180 then brief = brief:sub(1, 177) .. "…" end
            namespaceMap[#namespaceMap + 1] = {
                name = display(entry.name),
                brief = brief,
                shard = entry.shard,
            }
        end
    end
end

-- Authored pages get one shard each.
local pageRows = {}
for _, page in ipairs(context.pages or {}) do
    if page.hasUniqueId and page.documentation then
        pageRows[#pageRows + 1] = {
            title = page.title,
            source = relative(page.location.file),
            line = line(page.location),
            body = prose(page.documentation.description),
            isMarkdown = page.isMarkdown,
        }
    end
end
table.sort(pageRows, function(a, b) return a.source .. a.title < b.source .. b.title end)
for index, page in ipairs(pageRows) do
    page.shard = string.format("pages/%04d.md", index)
end

local pending, generated = {}, {}

-- Queue a file and flush the queue in parallel batches.
local function write(path, content)
    generated[#generated + 1] = path
    pending[#pending + 1] = { path = output .. "/" .. path, content = content }
    if #pending >= 128 then
        check(vibe.files.writeAll(pending))
        pending = {}
    end
end

-- Render a template and collapse runs of blank lines.
local function render(template, data)
    local rendered = vibe.templates.renderCached(templateDir .. template, data):value()
    return (rendered:gsub("\n\n\n+", "\n\n"))
end

local populatedFiles = 0
for _, row in ipairs(fileRows) do
    for index, entities in ipairs(row.chunks) do
        local path = entities[1].shard
        write(
            path,
            render("file.md", {
                path = row.path,
                entities = entities,
                part = index,
                parts = #row.chunks,
            })
        )
        populatedFiles = populatedFiles + 1
    end
end
for _, page in ipairs(pageRows) do
    write(page.shard, render("page.md", page))
end
write(
    "index.md",
    render("index.md", {
        root = root,
        namespace = rootNamespace,
        files = #fileRows,
        shards = populatedFiles,
        pages = #pageRows,
        entities = #catalog,
    })
)
write("map.md", render("map.md", { directories = directoryMap, namespaces = namespaceMap }))
write("files.tsv", render("files.tsv", { files = fileRows }))
write("catalog.tsv", render("catalog.tsv", { entries = catalog }))
if #pending > 0 then check(vibe.files.writeAll(pending)) end

-- Remove only stale shards named by a previous run of this generator.
local oldManifest = vibe.files.read(output .. "/.generated-files")
if not oldManifest:has_error() then
    local current = {}
    for _, path in ipairs(generated) do
        current[path] = true
    end
    for path in oldManifest:value():gmatch("[^\n]+") do
        if not current[path] and (path:match("^files/%d+%-?%d*%.md$") or path:match("^pages/%d+%.md$")) then
            os.remove(output .. "/" .. path)
        end
    end
end
check(vibe.files.write(output .. "/.generated-files", table.concat(generated, "\n") .. "\n"))
vibe.log.info(
    string.format(
        "Generated %d symbols in %d file shards and %d page shards at %s",
        #catalog,
        populatedFiles,
        #pageRows,
        output
    )
)
return true
