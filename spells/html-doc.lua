-- Generate a multipage HTML reference site with source pages and search.
-- Example: vibe cast html-doc paths=src root=. output=output/html
-- Pass paths=dir1:dir2, root=, readme=, exclude_markdown=, and output= to override the defaults.
assert(vibe, "Vibe Lua API is unavailable")

local defaultInputs = "src"
local args = vibe.args or {}
local inputs = args.paths or defaultInputs
local output = args.output or "output/html"
-- Hide a namespace prefix when root_namespace is supplied. IDs and links stay full.
local names = dofile(vibe.spellDir .. "/lib/names.lua")
local paths = dofile(vibe.spellDir .. "/lib/paths.lua")
local displayRootNamespace = names.root(args.root_namespace or "")

-- Drop the display root namespace from every qualified name in name, such as in a signature.
local displayName = names.displayer(displayRootNamespace)

local templateDir = vibe.spellDir .. "/templates/html_site/"
local patterns = { ".*\\.(h|hpp|cpp|ipp|md|markdown)$" }
local pendingWrites = {}
-- Relative paths this build writes, so the next build can drop pages that disappeared.
local writtenPaths = {}

-- Queue a page for writing. Root-relative links in nested pages get a "../" prefix per directory level.
local function write(path, content)
    -- Compile markers are spell-specific presentation metadata. Keep them in
    -- source views, but hide their first line in rendered documentation code.
    if path:match("%.html$") and not path:match("^sources/") then
        if content:find("// vibe: compile", 1, true) then
            content = content:gsub("(<pre[^>]*>%s*<code[^>]*>)[ \t]*// vibe: compile[ \t]*\r?\n", "%1")
        end
        -- Description links immediately after a fenced block belong on the block.
        if content:find("source-link source-icon", 1, true) then
            content = content:gsub(
                "(</code>)(</pre>)(%s*)(<a class=\"source%-link source%-icon\"[^>]*>[^<]*</a>)",
                "%1%4%2%3"
            )
        end
    end
    if path:match("%.html$") and path:find("/", 1, true) and not path:match("^sources/") then
        local depth = select(2, path:gsub("/", ""))
        local prefix = string.rep("../", depth)

        local function rewriteAttribute(attribute, url)
            if url:sub(1, 1) == "#" or url:sub(1, 1) == "/" or url:match("^[%a][%w+.-]*:") then
                return attribute .. "=\"" .. url .. "\""
            end
            if path:match("^sources/") and url:sub(1, 3) == "../" then url = url:sub(4) end
            return attribute .. "=\"" .. prefix .. url .. "\""
        end

        content = content:gsub("href=\"([^\"]+)\"", function(url) return rewriteAttribute("href", url) end)
        content = content:gsub("src=\"([^\"]+)\"", function(url) return rewriteAttribute("src", url) end)
    end
    writtenPaths[path] = true
    pendingWrites[#pendingWrites + 1] = { path = output .. "/" .. path, content = content }
end

-- Append the site scripts to a rendered page; pages with inline call graphs also get the graph scripts.
local function addScripts(template, html, sourcePrefix)
    local prefix = template == "source" and (sourcePrefix or "../") or ""
    local scripts = "<script src=\""
        .. prefix
        .. "search-index.js\" defer></script>"
        .. "<script src=\""
        .. prefix
        .. "kind-icons.js\" defer></script>"
        .. "<script src=\""
        .. prefix
        .. "site.js\" defer></script>"
    scripts = scripts
        .. "<script src=\""
        .. prefix
        .. "prism-cpp.min.js\" defer></script>"
        .. "<script src=\""
        .. prefix
        .. "prism-extra-languages.min.js\" defer></script>"
        .. "<script src=\""
        .. prefix
        .. "code-highlighting.js\" defer></script>"
    if template ~= "source" and html:find("data-callgraph", 1, true) then
        scripts = scripts
            .. "<script src=\"function-paths-data.js\" defer></script>"
            .. "<script src=\"cytoscape.min.js\" defer></script>"
            .. "<script src=\"callgraph-details.js\" defer></script>"
            .. "<script src=\"inline-callgraph.js\" defer></script>"
    end
    return html:gsub("</html>", scripts .. "</html>")
end

local alertTitles = { NOTE = "Note", TIP = "Tip", IMPORTANT = "Important", WARNING = "Warning", CAUTION = "Caution" }

-- CommonMark renders GitHub alerts as ordinary blockquotes. Recognize the
-- marker in the first paragraph after rendering, so the rest of the Markdown
-- (lists, code fences, links, and nested quotes) keeps its normal HTML.
local function renderMarkdownAlerts(html)
    if not html:find("<blockquote>", 1, true) then return html end
    local result, stack, cursor = {}, {}, 1
    while true do
        local opening = html:find("<blockquote>", cursor, true)
        local closing = html:find("</blockquote>", cursor, true)
        local at = opening and closing and math.min(opening, closing) or opening or closing
        if not at then break end
        result[#result + 1] = html:sub(cursor, at - 1)
        if opening and at == opening then
            local marker, kind = html:sub(opening, opening + 120):match("^(<blockquote>%s*<p>%[!([A-Z]+)%])")
            local title = alertTitles[kind]
            stack[#stack + 1] = title ~= nil
            if title then
                local after = opening + #marker
                local paragraphEnd = html:find("</p>", after, true)
                local firstLine = paragraphEnd and html:sub(after, paragraphEnd - 1):match("^([^\n]*)")
                if firstLine and firstLine:match("^%s*" .. title .. "%s*$") then after = after + #firstLine end
                if html:sub(after, after) == "\n" then after = after + 1 end
                local emptyFirstParagraph = html:sub(after, after + 3) == "</p>"
                if emptyFirstParagraph then after = after + 4 end
                result[#result + 1] = "<aside class=\"markdown-alert markdown-alert-"
                    .. kind:lower()
                    .. "\" role=\"note\" aria-label=\""
                    .. title
                    .. "\">"
                    .. "<p class=\"markdown-alert-title\">"
                    .. title
                    .. "</p>"
                    .. (emptyFirstParagraph and "" or "<p>")
                cursor = after
            else
                result[#result + 1] = "<blockquote>"
                cursor = opening + #"<blockquote>"
            end
        else
            result[#result + 1] = stack[#stack] and "</aside>" or "</blockquote>"
            stack[#stack] = nil
            cursor = closing + #"</blockquote>"
        end
    end
    result[#result + 1] = html:sub(cursor)
    return table.concat(result)
end

-- Render a page template, turn GitHub alerts into asides, and add the scripts.
local function render(template, data)
    data.displayRootNamespace = displayRootNamespace
    local html = vibe.renderCachedTemplateFile(templateDir .. template .. ".html", data):value()
    return addScripts(template, renderMarkdownAlerts(html), data.rootPrefix)
end

local normalizePath = paths.normalize

-- Normalized absolute path, resolving a relative path against the working directory.
local function absolutePath(path) return paths.absolute(path, os.getenv("PWD") or ".") end

local runStarted = vibe.monotonicSeconds()
local stageStarted, stageName = runStarted, nil

-- Start a named stage: report how long the previous one took and show the new one as status.
local function timedStatus(name)
    local now = vibe.monotonicSeconds()
    if stageName then vibe.message("info", string.format("HTML timing: %s: %.2f s", stageName, now - stageStarted)) end
    stageStarted, stageName = now, name
    vibe.status("HTML", name)
end

-- Report the last stage and the total time.
local function finishTiming()
    local now = vibe.monotonicSeconds()
    vibe.message("info", string.format("HTML timing: %s: %.2f s", stageName, now - stageStarted))
    vibe.message("info", string.format("HTML timing: Total: %.2f s", now - runStarted))
end

-- C++ sources and Markdown, minus the site templates. The project root defaults to the first input
-- when it has a README.md, else to its parent directory.
timedStatus("Finding input files")
local dirs = {}
for dir in inputs:gmatch("[^:]+") do
    dirs[#dirs + 1] = dir
end
if #dirs == 0 then vibe.fatal("paths must contain a source directory") end
local files = vibe.findFiles(dirs, patterns)
if files:has_error() then vibe.fatal(files:error()) end
files = files:value()
local sourceInputs = {}
for _, file in ipairs(files) do
    if not normalizePath(file):find("/spells/templates/", 1, true) then sourceInputs[#sourceInputs + 1] = file end
end
files = sourceInputs
if #files == 0 then vibe.fatal("No source files found") end
local firstInputIsProjectRoot = not vibe.readFile(dirs[1] .. "/README.md"):has_error()
local rootDir = args.root or (firstInputIsProjectRoot and dirs[1] or (dirs[1] .. "/.."))
local rootAbsolute = absolutePath(rootDir)

-- Path relative to the project root, using ".." for files outside it.
local function relativeFile(path)
    local absolute = absolutePath(path)
    local rootParts, fileParts = {}, {}
    for part in rootAbsolute:gmatch("[^/]+") do
        rootParts[#rootParts + 1] = part
    end
    for part in absolute:gmatch("[^/]+") do
        fileParts[#fileParts + 1] = part
    end
    local common = 0
    while rootParts[common + 1] and rootParts[common + 1] == fileParts[common + 1] do
        common = common + 1
    end
    local parts = {}
    for _ = common + 1, #rootParts do
        parts[#parts + 1] = ".."
    end
    for index = common + 1, #fileParts do
        parts[#parts + 1] = fileParts[index]
    end
    return table.concat(parts, "/")
end

-- A URL-safe file name: snake_case, at most 80 characters.
local function slug(name)
    local value = (name or "")
        :gsub("(%l)(%u)", "%1_%2")
        :gsub("(%u)(%u%l)", "%1_%2")
        :lower()
        :gsub("[^%w_]+", "_")
        :gsub("_+", "_")
        :gsub("^_+", "")
        :gsub("_+$", "")
    if value == "" then value = "unnamed" end
    if #value > 80 then value = value:sub(1, 80):gsub("_+$", "") end
    return value
end

-- 32-bit FNV-1a hash as eight hex digits, used to tell apart routes that would collide.
local function shortHash(value)
    local hash = 2166136261
    for index = 1, #value do
        hash = (hash * 16777619 + value:byte(index)) % 4294967296
    end
    return string.format("%08x", hash)
end

-- Project Markdown becomes authored pages.
local markdownFiles = vibe.findFiles({ rootDir }, { ".*\\.(md|markdown)$" })
if markdownFiles:has_error() then vibe.fatal(markdownFiles:error()) end
markdownFiles = markdownFiles:value()
local excludedMarkdown = {}
for path in (args.exclude_markdown or ""):gmatch("[^:]+") do
    excludedMarkdown[#excludedMarkdown + 1] = path:gsub("/$", "")
end
local function markdownExcluded(path)
    for _, excluded in ipairs(excludedMarkdown) do
        if path == excluded or path:sub(1, #excluded + 1) == excluded .. "/" then return true end
    end
    return false
end
local seen = {}
for _, file in ipairs(files) do
    seen[normalizePath(file)] = true
end
for _, file in ipairs(markdownFiles) do
    local key = normalizePath(file)
    local projectPath = relativeFile(file)
    -- Keep generated bundles and build output out of authored pages.
    if
        not seen[key]
        and not projectPath:match("^output/")
        and not projectPath:match("^build[^/]*/")
        and not projectPath:match("^%.[^/]*/")
        and not projectPath:match("^spells/templates/")
        and not markdownExcluded(projectPath)
    then
        files[#files + 1] = file
        seen[key] = true
    end
end
timedStatus(string.format("Parsing %d files", #files))
local project = vibe.project(files, { trees = files, distributeGroupDocs = true, markdownRoot = rootAbsolute })
if project:has_error() then vibe.fatal(project:error()) end
project = project:value()
local context = project:context()
timedStatus("Preparing page data")
local empty = {}

-- Anchor callables by their readable name and a hash of the shared C++ identity key, so anchors
-- stay short and do not depend on scan order. Anchors whose hashes collide use the hex-encoded
-- key instead; hex never contains "-", so the two forms cannot clash.
local function hexKey(key)
    return (key:gsub(".", function(char) return string.format("%02x", char:byte()) end))
end
local callables = {}
local anchorKeys, collidedAnchors = {}, {}
for _, list in ipairs({ context.functions, context.memberFunctions }) do
    for _, item in ipairs(list) do
        local anchor = slug(item.name:match("([^:]*)$")) .. "-" .. shortHash(item.identityKey)
        if anchorKeys[anchor] and anchorKeys[anchor] ~= item.identityKey then collidedAnchors[anchor] = true end
        anchorKeys[anchor] = anchorKeys[anchor] or item.identityKey
        item.siteAnchor = anchor
        callables[#callables + 1] = item
    end
end
for _, item in ipairs(callables) do
    if collidedAnchors[item.siteAnchor] then item.siteAnchor = hexKey(item.identityKey) end
end

-- Lua seeds string hashing per run, so pairs() order changes between runs. Walk
-- keyed tables in key order wherever the order can reach the output.
local function sortedPairs(map)
    local keys = {}
    for key in pairs(map) do
        keys[#keys + 1] = key
    end
    table.sort(keys)
    local index = 0
    return function()
        index = index + 1
        local key = keys[index]
        if key ~= nil then return key, map[key] end
    end
end

-- Index compile-time constructs (reflections, splices, expansions) by file for compile_time_constructs.
local constructsByFile = {}
for _, construct in ipairs(context.compileTimeConstructs or empty) do
    local location = construct.location
    if location.file then
        local path = normalizePath(location.file)
        constructsByFile[path] = constructsByFile[path] or {}
        table.insert(constructsByFile[path], construct)
    end
end

-- Constructs inside a callable's ranges, in source order. Splices are attached to the expansions
-- that contain them and reflected operands to their splices; only outermost constructs are returned.
local function compileTimeConstructs(item)
    local result, seen = {}, {}
    for _, range in ipairs(item.locations or empty) do
        if range.file then
            for _, construct in ipairs(constructsByFile[normalizePath(range.file)] or empty) do
                local location = construct.location
                if range.start.byte <= location.start.byte and location["end"].byte <= range["end"].byte then
                    local key = location.file .. ":" .. location.start.byte
                    if not seen[key] then
                        result[#result + 1] = construct
                        seen[key] = true
                    end
                end
            end
        end
    end
    table.sort(result, function(a, b)
        if a.location.file ~= b.location.file then return a.location.file < b.location.file end
        return a.location.start.byte < b.location.start.byte
    end)

    local function contains(outer, inner)
        return outer.location.file == inner.location.file
            and outer.location.start.byte <= inner.location.start.byte
            and inner.location["end"].byte <= outer.location["end"].byte
    end

    for _, construct in ipairs(result) do
        if construct.kind == "expansion" then
            construct.siteSplices = {}
            for _, nested in ipairs(result) do
                if nested.kind == "splice" and contains(construct, nested) then
                    construct.siteSplices[#construct.siteSplices + 1] = nested
                end
            end
        elseif construct.kind == "splice" then
            for _, nested in ipairs(result) do
                if nested.kind == "reflection" and contains(construct, nested) then
                    construct.siteReflectedOperand = nested.operand
                    break
                end
            end
        end
    end
    local visible = {}
    for _, construct in ipairs(result) do
        local nested = false
        for _, outer in ipairs(result) do
            if outer ~= construct and contains(outer, construct) then
                if
                    (construct.kind == "reflection" and (outer.kind == "splice" or outer.kind == "expansion"))
                    or (construct.kind == "splice" and outer.kind == "expansion")
                then
                    nested = true
                    break
                end
            end
        end
        if not nested then visible[#visible + 1] = construct end
    end
    return visible
end

-- Precompute per-callable data used by the function templates.
for _, category in ipairs({ "functions", "memberFunctions" }) do
    for _, item in ipairs(context[category] or empty) do
        item.siteCompileTimeConstructs = compileTimeConstructs(item)
    end
end
-- Doxygen's heading for each tag; @par and @xrefitem supply their own title, and a value or exception type is
-- shown as code beside the heading.
local tagLabels = {
    attention = "Attention",
    author = "Author",
    bug = "Bug",
    copyright = "Copyright",
    date = "Date",
    deprecated = "Deprecated",
    important = "Important",
    invariant = "Invariant",
    note = "Note",
    post = "Postcondition",
    pre = "Precondition",
    remark = "Remarks",
    ["return"] = "Returns",
    retval = "Return value",
    since = "Since",
    test = "Test",
    throws = "Throws",
    todo = "Todo",
    version = "Version",
    warning = "Warning",
}
local titledTags = { par = true, xrefitem = true }
local function labelTags(documentation)
    for _, tag in ipairs(documentation and documentation.tags or empty) do
        if titledTags[tag.kind] then
            tag.siteLabel = tag.name or ""
        else
            tag.siteLabel = tagLabels[tag.kind] or (tag.kind:sub(1, 1):upper() .. tag.kind:sub(2))
            if tag.name and tag.name ~= "" then tag.siteSubject = tag.name end
        end
    end
end
for _, category in ipairs({
    "namespaces",
    "classes",
    "structs",
    "unions",
    "concepts",
    "enums",
    "typeAliases",
    "variables",
    "functions",
    "memberFunctions",
    "macros",
    "files",
    "modules",
    "pages",
}) do
    for _, item in ipairs(context[category] or empty) do
        labelTags(item.documentation)
        for _, enumerator in ipairs(item.enumerators or empty) do
            labelTags(enumerator.documentation)
        end
    end
end
for _, category in ipairs({ "functions", "memberFunctions" }) do
    for _, item in ipairs(context[category] or empty) do
        item.siteExceptions = {}
        for _, tag in ipairs(item.documentation and item.documentation.tags or empty) do
            if tag.kind == "throws" then item.siteExceptions[#item.siteExceptions + 1] = tag end
        end
    end
end
-- Every input file gets a source page. source_pages maps both the written and the normalized path to its URL.
local sourcePages, sourceFiles = {}, {}
local sourceRouteClaims = {}
local sourceRoutesFrozen = false

-- The source page URL for a file, mirroring its project path; a hash suffix resolves collisions.
local function sourceRoute(file)
    local parts = {}
    for part in relativeFile(file):gmatch("[^/]+") do
        parts[#parts + 1] = slug(part)
    end
    local base = "sources/" .. table.concat(parts, "/")
    local candidate = base .. ".html"
    if sourceRouteClaims[candidate] then candidate = base .. "_" .. shortHash(relativeFile(file)) .. ".html" end
    assert(not sourceRouteClaims[candidate], "Duplicate source route: " .. candidate)
    sourceRouteClaims[candidate] = true
    return candidate
end

for _, file in ipairs(files) do
    if not sourcePages[file] then
        local url = sourceRoute(file)
        sourcePages[file] = url
        sourcePages[normalizePath(file)] = url
        sourceFiles[#sourceFiles + 1] = { file = file, url = url }
    end
end
local extraSource = rootAbsolute .. "/.github/scripts/levelization"
if not vibe.readFile(extraSource):has_error() and not sourcePages[extraSource] then
    local url = sourceRoute(extraSource)
    sourcePages[extraSource] = url
    sourcePages[normalizePath(extraSource)] = url
    sourceFiles[#sourceFiles + 1] = { file = extraSource, url = url }
end
-- Images referenced by documentation are copied into site-assets/ and their URLs rewritten.
local imageUrls, copiedImages = {}, {}
local imageCount = 0
local imageExtensions = {
    png = true,
    jpg = true,
    jpeg = true,
    gif = true,
    webp = true,
    svg = true,
    avif = true,
    bmp = true,
    ico = true,
}

-- Copy a relative image link's target into the site once and record its new URL. External links are left alone.
local function addImage(image)
    local file = image.location and image.location.file
    local url = image.url
    if not file or not url or url:match("^/") or url:match("^//") or url:match("^[%a][%w+.-]*:") then return end
    local urlPath = url:match("^([^?#]+)")
    if not urlPath then return end
    urlPath = urlPath:gsub("%%(%x%x)", function(hex) return string.char(tonumber(hex, 16)) end)
    local extension = urlPath:match("%.([%a%d]+)$")
    extension = extension and extension:lower()
    if not imageExtensions[extension] then return end
    local directory = file:match("^(.*)/[^/]+$") or "."
    local source = directory .. "/" .. urlPath
    local destination = copiedImages[source]
    if not destination then
        local contents = vibe.readFile(source)
        if contents:has_error() then
            local line = image.location.start and image.location.start.line or 0
            vibe.message("warn", ("%s:%d: image '%s' not found"):format(file, line, url))
            return
        end
        imageCount = imageCount + 1
        destination = "site-assets/" .. imageCount .. "." .. extension
        write(destination, contents:value())
        copiedImages[source] = destination
    end
    imageUrls[file] = imageUrls[file] or {}
    imageUrls[file][url] = destination .. (url:match("(#.*)$") or "")
end

for _, page in ipairs(context.pages) do
    for _, image in ipairs(page.images or empty) do
        addImage(image)
    end
    for _, image in ipairs(page.documentation.images or empty) do
        addImage(image)
    end
end
for _, category in ipairs({
    "namespaces",
    "classes",
    "structs",
    "unions",
    "concepts",
    "functions",
    "memberFunctions",
    "variables",
    "typeAliases",
    "enums",
    "macros",
    "files",
    "modules",
}) do
    for _, entity in ipairs(context[category] or empty) do
        if entity.hasDocumentation then
            for _, image in ipairs(entity.documentation.images or empty) do
                addImage(image)
            end
        end
    end
end
-- Frozen tables are shared with the parallel template renderer without copying.
local frozenSourcePages = vibe.freezeTable(sourcePages)
local frozenTypeDeclarations = vibe.freezeTable(context.typeDeclarations or empty)
local shared = {
    sourcePages = frozenSourcePages,
    markdownPagePaths = vibe.freezeTable(context.markdownPagePaths or empty),
    documentationImageUrls = imageUrls,
}

-- Documentation page URLs. The top-level listing pages are reserved up front.
local routes, claimedRoutes =
    {}, {
        ["index.html"] = true,
        ["classes.html"] = true,
        ["namespaces.html"] = true,
        ["concepts.html"] = true,
        ["pages.html"] = true,
        ["relationships.html"] = true,
        ["namespace-map.html"] = true,
        ["topics.html"] = true,
    }

-- The page URL for an entity: its qualified name as a directory path, with a hash suffix on collision.
-- Routes are stable per key and cannot be created once pages start rendering.
local function route(key, name, kind)
    if routes[key] then return routes[key] end
    assert(not routes.frozen, "Documentation route created after preparation: " .. key)
    local parts = names.components(name)
    for index, part in ipairs(parts) do
        parts[index] = slug(part)
    end
    if #parts == 0 then parts[1] = slug(kind) end
    local base = table.concat(parts, "/")
    if kind == "namespace" then
        base = base .. "/namespace"
    elseif kind == "concept" then
        base = base .. "_concept"
    end
    local candidate = base .. ".html"
    if claimedRoutes[candidate] then candidate = base .. "_" .. shortHash(key) .. ".html" end
    assert(not claimedRoutes[candidate], "Duplicate documentation route: " .. candidate)
    claimedRoutes[candidate], routes[key] = true, candidate
    return candidate
end

-- The page URL of the index-th item of a listing category (classes covers structs and unions too).
local function filename(kind, index)
    local item
    if kind == "classes" then
        item = context.classes[index]
        if not item then item = context.structs[index - #context.classes] end
        if not item then item = context.unions[index - #context.classes - #context.structs] end
    elseif kind == "pages" then
        item = context.pages[index]
    elseif kind == "namespaces" then
        item = context.namespaces[index]
    elseif kind == "concepts" then
        item = context.concepts[index]
    elseif kind == "files" then
        item = context.files[index]
    end
    if not item then return kind .. "-" .. index .. ".html" end
    local name = kind == "pages" and (item.title or item.name) or item.name
    if kind == "files" then
        name = "files::" .. relativeFile(name):gsub("/", "::")
    elseif kind == "pages" then
        name = "pages::" .. (name or "")
    end
    return route(
        kind .. ":" .. index,
        name,
        kind == "classes" and item.kind
            or kind == "namespaces" and "namespace"
            or kind == "concepts" and "concept"
            or kind
    )
end

local scopeName = names.scope
local shortName = names.short

-- Build the class hierarchy: records nested in their enclosing record or namespace.
-- Returns the records and the rows of the collapsible hierarchy table.
local function recordNodes()
    local nodes, namespaces, namespaceLinks = {}, {}, {}
    for i, namespace in ipairs(context.namespaces) do
        local name = namespace.name
        namespaces[name] = {
            kind = "namespace",
            name = name,
            item = namespace,
            url = filename("namespaces", i),
            children = {},
        }
        namespaceLinks[#namespaceLinks + 1] = namespaces[name]
    end
    local records = {}
    for _, source in ipairs({ { "classes", "class" }, { "structs", "struct" }, { "unions", "union" } }) do
        for _, item in ipairs(context[source[1]]) do
            local node = {
                kind = source[2],
                name = item.name,
                item = item,
                url = filename("classes", #records + 1),
                children = {},
            }
            records[#records + 1] = node
            if item.name ~= "" and not nodes[item.name] then nodes[item.name] = node end
        end
    end
    local roots = {}

    local function attach(parent, child)
        local siblings = parent and parent.children or roots
        siblings[#siblings + 1] = child
    end

    for _, namespace in ipairs(namespaceLinks) do
        local parentName = scopeName(namespace.name)
        attach(namespaces[parentName], namespace)
    end
    for _, record in ipairs(records) do
        local parent = nodes[record.item.enclosingRecord]
        if not parent then
            local scope = scopeName(record.name)
            while scope and not namespaces[scope] do
                scope = scopeName(scope)
            end
            parent = namespaces[scope]
        end
        attach(parent, record)
    end

    local function sortChildren(children)
        table.sort(children, function(a, b)
            if a.kind == "namespace" and b.kind ~= "namespace" then return true end
            if b.kind == "namespace" and a.kind ~= "namespace" then return false end
            return a.name < b.name
        end)
        for _, child in ipairs(children) do
            sortChildren(child.children)
        end
    end

    sortChildren(roots)
    local rows = {}

    local function visit(node, depth)
        local label = node.name ~= "" and displayName(shortName(node.name)) or "Anonymous union"
        rows[#rows + 1] = {
            kind = node.kind,
            name = node.name,
            displayName = label,
            depth = depth,
            hasChildren = #node.children > 0,
            indent = 12 + depth * 24,
            url = node.url,
            documentation = node.item.documentation,
            hasDocumentation = node.item.hasDocumentation,
        }
        for _, child in ipairs(node.children) do
            visit(child, depth + 1)
        end
    end

    for _, root in ipairs(roots) do
        visit(root, 0)
    end
    return records, rows
end

-- Group aliases, enums, and fields under the record that declares them.
local records, classRows = recordNodes()
local recordByName, recordContents = {}, {}
for _, record in ipairs(records) do
    if record.name ~= "" then
        recordByName[record.name] = true
        recordContents[record.name] = { aliases = {}, enums = {}, fields = {} }
    end
end

-- The innermost record whose name is a scope of name.
local function enclosingRecord(name)
    local scope = scopeName(name)
    while scope do
        if recordByName[scope] then return scope end
        scope = scopeName(scope)
    end
    return nil
end

for _, alias in ipairs(context.typeAliases) do
    alias.siteShortName = shortName(alias.name)
    local owner = enclosingRecord(alias.name)
    if owner then table.insert(recordContents[owner].aliases, alias) end
end
for _, enum in ipairs(context.enums) do
    enum.siteShortName = shortName(enum.name)
    local owner = enclosingRecord(enum.name)
    if owner then table.insert(recordContents[owner].enums, enum) end
end

-- True for a const object type; a pointer or reference to const is not itself const.
local function isConstVariableType(variableType)
    if variableType:match("%sconst%s*$") then return true end
    local rest = variableType:match("^%s*const%s+(.+)$")
    if not rest then return false end
    local templateDepth = 0
    for index = 1, #rest do
        local character = rest:sub(index, index)
        if character == "<" then
            templateDepth = templateDepth + 1
        elseif character == ">" then
            templateDepth = math.max(0, templateDepth - 1)
        elseif templateDepth == 0 and (character == "*" or character == "&") then
            return false
        end
    end
    return true
end

-- Only constants show their initializer as a value.
for _, variable in ipairs(context.variables) do
    variable.siteShortName = shortName(variable.name)
    local variableType = variable.type or ""
    local isConstant = variable.isConstexpr or isConstVariableType(variableType)
    variable.siteHasValue = isConstant and variable.initializer ~= ""
    local owner = variable.className ~= "" and variable.className or enclosingRecord(variable.name)
    if owner and recordContents[owner] then table.insert(recordContents[owner].fields, variable) end
end

-- True when any field shows a value.
local function hasConstantValues(fields)
    for _, field in ipairs(fields) do
        if field.siteHasValue then return true end
    end
    return false
end

-- Member functions and fields by owning record, and fields by the anonymous union that holds them.
local membersByOwner, fieldsByOwner = {}, {}
local anonymousUnionFields = {}

-- A key identifying a source range.
local function rangeKey(range)
    if not range or not range.file or not range.start or not range["end"] then return nil end
    return normalizePath(range.file) .. "\0" .. range.start.byte .. "\0" .. range["end"].byte
end

-- Append item to index[owner].
local function add(index, owner, item)
    if not owner or owner == "" then return end
    index[owner] = index[owner] or {}
    index[owner][#index[owner] + 1] = item
end

for _, member in ipairs(context.memberFunctions) do
    add(membersByOwner, member.className, member)
end
for _, variable in ipairs(context.variables) do
    add(fieldsByOwner, variable.className, variable)
    local key = rangeKey(variable.anonymousUnion)
    if key then
        anonymousUnionFields[key] = anonymousUnionFields[key] or {}
        anonymousUnionFields[key][#anonymousUnionFields[key] + 1] = variable
    end
end
local nestedByOwner = {}
for _, record in ipairs(records) do
    add(nestedByOwner, record.item.enclosingRecord, record)
end

-- Group every top-level entity under its containing namespace for the namespace pages.
local namespaceNames, namespaceContents = {}, {}
for _, namespace in ipairs(context.namespaces) do
    namespaceNames[namespace.name] = true
    namespaceContents[namespace.name] = {
        namespaces = {},
        records = {},
        concepts = {},
        functions = {},
        aliases = {},
        enums = {},
        variables = {},
    }
end

-- The innermost known namespace that contains name.
local function containingNamespace(name)
    local scope = scopeName(name)
    while scope and not namespaceNames[scope] do
        scope = scopeName(scope)
    end
    return scope
end

local function addToNamespace(name, category, item)
    local scope = containingNamespace(name)
    if scope then
        local entries = namespaceContents[scope][category]
        entries[#entries + 1] = item
    end
end

for index, namespace in ipairs(context.namespaces) do
    addToNamespace(namespace.name, "namespaces", { name = namespace.name, url = filename("namespaces", index) })
end
for _, record in ipairs(records) do
    if record.item.enclosingRecord == "" then addToNamespace(record.name, "records", record) end
end
for index, concept in ipairs(context.concepts) do
    addToNamespace(concept.name, "concepts", { name = concept.name, url = filename("concepts", index), item = concept })
end
for _, functionItem in ipairs(context.functions) do
    functionItem.siteIndex = functionItem.siteAnchor
    addToNamespace(functionItem.name, "functions", functionItem)
end
for _, alias in ipairs(context.typeAliases) do
    if not enclosingRecord(alias.name) then addToNamespace(alias.name, "aliases", alias) end
end
for _, enum in ipairs(context.enums) do
    if not enclosingRecord(enum.name) then addToNamespace(enum.name, "enums", enum) end
end
for _, variable in ipairs(context.variables) do
    if (not variable.className or variable.className == "") and not enclosingRecord(variable.name) then
        addToNamespace(variable.name, "variables", variable)
    end
end

-- Rows of the namespace hierarchy table. With concepts, only namespaces that lead to a concept are kept.
local function namespaceHierarchy(withConcepts)
    local namespaces, roots = {}, {}
    for index, item in ipairs(context.namespaces) do
        namespaces[item.name] = {
            kind = "namespace",
            name = item.name,
            item = item,
            url = filename("namespaces", index),
            children = {},
        }
    end
    for _, node in sortedPairs(namespaces) do
        local parentName = scopeName(node.name)
        local parent = namespaces[parentName]
        local siblings = parent and parent.children or roots
        siblings[#siblings + 1] = node
    end
    if withConcepts then
        for index, item in ipairs(context.concepts) do
            local node = {
                kind = "concept",
                name = item.name,
                item = item,
                url = filename("concepts", index),
                children = {},
            }
            local scope = scopeName(item.name)
            while scope and not namespaces[scope] do
                scope = scopeName(scope)
            end
            local parent = namespaces[scope]
            local siblings = parent and parent.children or roots
            siblings[#siblings + 1] = node
            while parent do
                parent.used = true
                parent = namespaces[scopeName(parent.name)]
            end
        end
    end
    local rows = {}

    local function visit(node, depth)
        if withConcepts and node.kind == "namespace" and not node.used then return end
        local hasChildren = false
        for _, child in ipairs(node.children) do
            if not withConcepts or child.kind ~= "namespace" or child.used then
                hasChildren = true
                break
            end
        end
        rows[#rows + 1] = {
            kind = node.kind,
            displayName = displayName(shortName(node.name)),
            depth = depth,
            hasChildren = hasChildren,
            indent = 12 + depth * 24,
            url = node.url,
            documentation = node.item.documentation,
            hasDocumentation = node.item.hasDocumentation,
        }
        table.sort(node.children, function(a, b)
            if a.kind ~= b.kind then return a.kind == "namespace" end
            return a.name < b.name
        end)
        for _, child in ipairs(node.children) do
            visit(child, depth + 1)
        end
    end

    table.sort(roots, function(a, b)
        if a.kind ~= b.kind then return a.kind == "namespace" end
        return a.name < b.name
    end)
    for _, node in ipairs(roots) do
        visit(node, 0)
    end
    return rows
end

local namespaceRows = namespaceHierarchy(false)
local conceptRows = namespaceHierarchy(true)
local recordUrls = {}
local recordByQualifiedName = {}
for _, record in ipairs(records) do
    recordByQualifiedName[record.name] = record.item
end

-- Accessible members inherited from documented bases, with access narrowed by the inheritance path.
local function inheritedMembers(record)
    local entries, visited = {}, {}

    local function add(kind, item, owner, access, url)
        if item.access == "private" or not url then return end
        local effective = access == "private" and "private" or access == "protected" and "protected" or item.access
        entries[#entries + 1] = {
            kind = kind,
            name = displayName(shortName(item.name)),
            owner = displayName(shortName(owner)),
            access = effective,
            url = url,
        }
    end

    local function visit(base, access)
        local name = base.qualifiedName ~= "" and base.qualifiedName or base.type
        local item = recordByQualifiedName[name]
        local key = name .. "\0" .. access
        if not item or not recordUrls[name] or visited[key] then return end
        visited[key] = true
        local url = recordUrls[name]
        for index, member in ipairs(membersByOwner[name] or empty) do
            if not member.isConstructor and not member.isDestructor then
                add("method", member, name, access, url .. "#member-" .. member.siteAnchor)
            end
        end
        local contents = recordContents[name] or { fields = empty, aliases = empty, enums = empty }
        for _, field in ipairs(contents.fields) do
            add("field", field, name, access, url .. "#variable-" .. field.name)
        end
        for _, alias in ipairs(contents.aliases) do
            add("alias", alias, name, access, url .. "#alias-" .. alias.name)
        end
        for _, enum in ipairs(contents.enums) do
            add("enum", enum, name, access, url .. "#enum-" .. enum.name)
        end
        for _, parent in ipairs(item.bases or empty) do
            visit(parent, access == "public" and parent.access or access)
        end
    end

    for _, base in ipairs(record.item.bases or empty) do
        visit(base, base.access)
    end
    table.sort(entries, function(a, b)
        if a.owner ~= b.owner then return a.owner < b.owner end
        if a.kind ~= b.kind then return a.kind < b.kind end
        return a.name < b.name
    end)
    return entries
end

local categories = {
    { key = "pages", title = "Pages", items = context.pages },
    { key = "classes", title = "Classes", items = records },
    { key = "namespaces", title = "Namespaces", items = context.namespaces },
    { key = "concepts", title = "Concepts", items = context.concepts },
}

local links = dofile(vibe.spellDir .. "/lib/site_links.lua").new()
local pageUrls, fragmentUrls = {}, links.fragments
local fileUrls = {}
for index, file in ipairs(context.files) do
    fileUrls[normalizePath(file.name)] = filename("files", index)
end
local globalSymbols = {}

-- The page URL of an entity documented on its own page because no namespace page holds it.
local function globalSymbol(kind, item)
    if kind == "file" then
        local url = fileUrls[normalizePath(item.name)]
        assert(url, "No file page for " .. item.name)
        return url
    end
    local key = kind == "function" and ("symbol:" .. item.identityKey) or ("symbol:" .. (#globalSymbols + 1))
    local name = kind == "function" and (item.name .. "_" .. shortHash(item.identityKey)) or item.name
    local url = route(key, name, kind)
    globalSymbols[#globalSymbols + 1] = { kind = kind, item = item, url = url }
    return url
end

local namespaceUrls = {}

-- The source page line link for a range.
local function sourceLocation(range)
    if not range or not range.file or not range.start or not range.start.line then return nil end
    local source = sourcePages[range.file]
    return source and (source .. "#L" .. range.start.line) or nil
end

-- Let source page line links point back to the item's documentation.
local function addLocations(item, url)
    for _, range in ipairs(item.locations or { item.location }) do
        local key = sourceLocation(range)
        links:location(key, url)
    end
end

-- Register the explicit anchors in a description so references to them resolve to url.
local function addAnchors(doc, url)
    if not doc then return end
    for _, group in ipairs({ doc.briefAnchors or empty, doc.descriptionAnchors or empty }) do
        for _, anchor in ipairs(group) do
            if anchor.hasUniqueId then fragmentUrls["anchor-" .. anchor.id] = url .. "#anchor-" .. anchor.id end
        end
    end
end

-- Assign every documented entity its URL and register its anchors and source locations.
-- Members are numbered within their record; free functions are anchored on their namespace page.
for index, page in ipairs(context.pages) do
    local url = filename("pages", index)
    if page.hasUniqueId then pageUrls[page.id] = url end
    links:register(page, url)
    addLocations(page, url)
    addAnchors(page.documentation, url)
    for _, anchor in ipairs(page.anchors or empty) do
        if anchor.hasUniqueId then fragmentUrls["anchor-" .. anchor.id] = url .. "#anchor-" .. anchor.id end
    end
end
for index, record in ipairs(records) do
    local url = filename("classes", index)
    if record.name ~= "" then
        recordUrls[record.name] = url
        fragmentUrls[record.kind .. "-" .. record.name] = url
    end
    links:register(record.item, url)
    addLocations(record.item, url)
    addAnchors(record.item.documentation, url)
end
for index, namespace in ipairs(context.namespaces) do
    local url = filename("namespaces", index)
    namespaceUrls[namespace.name] = url
    fragmentUrls["namespace-" .. namespace.name] = url
    links:register(namespace, url)
    addLocations(namespace, url)
    addAnchors(namespace.documentation, url)
end
for index, concept in ipairs(context.concepts) do
    local url = filename("concepts", index)
    fragmentUrls["concept-" .. concept.name] = url
    links:register(concept, url)
    addLocations(concept, url)
    addAnchors(concept.documentation, url)
end
for _, member in ipairs(context.memberFunctions) do
    local url = recordUrls[member.className]
    if url then
        local target = url .. "#member-" .. member.siteAnchor
        links:register(member, target)
        addLocations(member, target)
        fragmentUrls["function-" .. member.name] = target
    end
end
for _, functionItem in ipairs(context.functions) do
    local scope = containingNamespace(functionItem.name)
    local namespaceUrl = namespaceUrls[scope]
    local url = namespaceUrl or globalSymbol("function", functionItem)
    if url then
        local target = namespaceUrl and (url .. "#function-" .. functionItem.siteAnchor) or url
        links:register(functionItem, target)
        addLocations(functionItem, target)
        fragmentUrls["function-" .. functionItem.name] = target
    end
end
-- Link each explicit specialization or instantiation to its template.
local callablesByIdentity = {}
for _, category in ipairs({ "functions", "memberFunctions" }) do
    for _, item in ipairs(context[category] or empty) do
        callablesByIdentity[item.identityKey] = item
    end
end
for _, category in ipairs({ "functions", "memberFunctions" }) do
    for _, item in ipairs(context[category] or empty) do
        local primary = item.specializationOf and callablesByIdentity[item.specializationOf]
        if primary then
            local owner = primary.className or ""
            local name = owner ~= "" and (owner .. "::" .. primary.name) or primary.name
            local instantiation = (item.templateKind or ""):find("^explicit%-instantiation") ~= nil
            item.siteSpecializationOf = {
                label = instantiation and "Instantiation of" or "Specialization of",
                name = displayName(name),
                url = links:url(primary),
            }
        end
    end
end
-- Link reflection constructs to the records they reflect, and list the reflecting functions on each record.
local reflectedRecords = {}
for _, record in ipairs(records) do
    reflectedRecords[record.name] = record.item
    record.item.siteReflectedBy = {}
end

-- Resolve a written type through the project model, then look up its rendered entity.
local function indexedType(name, scope, index)
    if not name or not name:gsub("^::", ""):match("^[%a_][%w_:]*$") then return nil end
    local function lookup(candidate)
        local direct = index[candidate]
        if direct then return direct end
        local resolved = project:resolveType(candidate)
        return resolved and index[resolved.name]
    end
    if name:sub(1, 2) == "::" then return lookup(name) end
    while scope and scope ~= "" do
        local found = lookup(scope .. "::" .. name)
        if found then return found end
        scope = scopeName(scope)
    end
    return lookup("::" .. name)
end

local function reflectedRecord(name, scope) return indexedType(name, scope, reflectedRecords) end

local reflectedBySeen = {}
for _, category in ipairs({ "functions", "memberFunctions" }) do
    for _, item in ipairs(context[category] or empty) do
        local url = links:url(item)
        local scope = item.className and item.className ~= "" and item.className or containingNamespace(item.name)
        for _, construct in ipairs(item.siteCompileTimeConstructs or empty) do
            local targetName = construct.kind == "reflection" and construct.operand
                or construct.siteReflectedOperand
                or construct.collectionTarget
            local target = reflectedRecord(targetName, scope)
            if target then construct.siteTargetUrl = recordUrls[target.name] end
        end
        for _, range in ipairs(item.locations or empty) do
            for _, construct in ipairs(constructsByFile[normalizePath(range.file or "")] or empty) do
                local location = construct.location
                if
                    construct.kind == "reflection"
                    and url
                    and range.start.byte <= location.start.byte
                    and location["end"].byte <= range["end"].byte
                then
                    local target = reflectedRecord(construct.operand, scope)
                    if target then
                        local key = target.name .. "\0" .. url
                        if not reflectedBySeen[key] then
                            reflectedBySeen[key] = true
                            target.siteReflectedBy[#target.siteReflectedBy + 1] = {
                                name = displayName(item.name),
                                url = url,
                            }
                        end
                    end
                end
            end
        end
    end
end
for _, variable in ipairs(context.variables) do
    local url = recordUrls[variable.className]
        or namespaceUrls[containingNamespace(variable.name)]
        or globalSymbol("variable", variable)
    if url then
        local target = url .. "#variable-" .. variable.name
        links:register(variable, target)
        addLocations(variable, target)
        fragmentUrls["variable-" .. variable.name] = target
    end
end
for _, entry in ipairs({ { "typeAliases", "alias" }, { "enums", "enum" } }) do
    for _, item in ipairs(context[entry[1]]) do
        local owner = enclosingRecord(item.name)
        local url = recordUrls[owner] or namespaceUrls[containingNamespace(item.name)] or globalSymbol(entry[2], item)
        if url then
            local target = url .. "#" .. entry[2] .. "-" .. item.name
            links:register(item, target)
            addLocations(item, target)
            fragmentUrls[entry[2] .. "-" .. item.name] = target
        end
    end
end
for _, entry in ipairs({ { "macros", "macro" }, { "files", "file" }, { "modules", "module" } }) do
    for _, item in ipairs(context[entry[1]] or empty) do
        local url = globalSymbol(entry[2], item)
        links:register(item, url)
        addLocations(item, url)
        addAnchors(item.documentation, url)
        if item.name and item.name ~= "" then fragmentUrls[entry[2] .. "-" .. item.name] = url end
    end
end

-- Template data for a source page: numbered lines, includes, and the highlight language.
local function sourceData(file, contents, url)
    local lines, includes = {}, {}
    for line in (contents .. "\n"):gmatch("(.-)\n") do
        local quote, target = line:match("^%s*#%s*include%s*([<\"])([^>\"]+)[>\"]")
        if target then includes[#includes + 1] = { quote = quote, target = target } end
        lines[#lines + 1] = { number = #lines + 1, text = line:gsub("\r$", "") }
    end
    local extension = file:match("%.([^./]+)$")
    local language = ({
        h = "cpp",
        hpp = "cpp",
        cpp = "cpp",
        ipp = "cpp",
        md = "markdown",
        markdown = "markdown",
    })[extension] or (file:match("/levelization$") and "bash") or "plain"
    local rootPrefix = string.rep("../", select(2, url:gsub("/", "")))
    return {
        title = relativeFile(file),
        language = language,
        lines = lines,
        includes = includes,
        rootPrefix = rootPrefix,
    }
end

local function writeSource(file, url, contents) write(url, render("source", sourceData(file, contents, url))) end

-- Resolve the links in rendered HTML: collapse line ranges, map page and anchor fragments to their pages,
-- and point source links at documentation. When origin (the Markdown file) is given, relative links to
-- project files become source pages, created on demand until routes are frozen.
local function rewriteLinks(html, origin)
    if html:find("href=\"sources/", 1, true) then
        html = html:gsub("(href=\"sources/[^\"#]+%.html#L%d+)%-L%d+", "%1")
    end
    if html:find("href=\"#page-", 1, true) then
        html = html:gsub("href=\"#page%-([^\"]+)\"", function(fragment)
            local url = pageUrls[fragment]
            if url then return "href=\"" .. url .. "\"" end
            for id, target in sortedPairs(pageUrls) do
                if fragment:sub(1, #id + 9) == id .. "-heading-" then
                    return "href=\"" .. target .. "#page-" .. fragment .. "\""
                end
            end
            return "href=\"#page-" .. fragment .. "\""
        end)
    end
    if html:find("href=\"#", 1, true) then
        html = html:gsub(
            "href=\"#([^\"]+)\"",
            function(fragment) return "href=\"" .. (links:fragment_url(fragment) or ("#" .. fragment)) .. "\"" end
        )
    end
    if html:find("<a class=\"source-link\"", 1, true) then
        html = html:gsub("<a class=\"source%-link\" href=\"([^\"]+)\">([^<]*)</a>", function(href, label)
            local target = links:location_url(href)
            return "<a class=\"source-link\" href=\"" .. (target or href) .. "\">" .. label .. "</a>"
        end)
    end
    if origin then
        html = html:gsub("href=\"([^\"]+)\"", function(href)
            if
                href == "site.css"
                or href == "entity.css"
                or href:sub(1, 1) == "#"
                or href:sub(1, 1) == "/"
                or href:match("^[%a][%w+.-]*:")
            then
                return "href=\"" .. href .. "\""
            end
            local path, suffix = href:match("^([^?#]+)(.*)$")
            if not path then return "href=\"" .. href .. "\"" end
            if claimedRoutes[path] then return "href=\"" .. href .. "\"" end
            local target = normalizePath((origin:match("^(.*)/[^/]+$") or ".") .. "/" .. path)
            if target:sub(1, #rootAbsolute + 1) ~= rootAbsolute .. "/" then return "href=\"" .. href .. "\"" end
            local url = sourcePages[target]
            if not url then
                local contents = vibe.readFile(target)
                local basename = path:gsub("^%./", "")
                if contents:has_error() and not basename:find("/", 1, true) then
                    local rootTarget = rootAbsolute .. "/" .. basename
                    local rootContents = vibe.readFile(rootTarget)
                    if not rootContents:has_error() then
                        target, contents = rootTarget, rootContents
                        url = sourcePages[target]
                    end
                end
                if contents:has_error() then return "href=\"" .. href .. "\"" end
                if not url then
                    assert(
                        not sourceRoutesFrozen,
                        "Source route discovered after preparation: " .. target .. " from " .. tostring(origin)
                    )
                    url = sourceRoute(target)
                    sourcePages[target] = url
                    writeSource(target, url, contents:value())
                end
            end
            suffix = suffix:gsub("^#L(%d+)%-L%d+$", "#L%1")
            return "href=\"" .. url .. suffix .. "\""
        end)
    end
    return html
end

-- Render Markdown links once before page generation. Relative links can refer
-- to files outside the scanned C++ paths, so discover those source routes now.
timedStatus("Discovering linked source pages")
shared.readmePath = args.readme or (rootAbsolute .. "/README.md")
do
    local processed = {}

    local function discoverMarkdown(file)
        local contents = vibe.readFile(file)
        if not contents:has_error() then
            local page = {
                id = "",
                hasUniqueId = false,
                location = { file = file },
                documentation = { description = contents:value() },
            }
            local html = vibe.renderTemplate(
                "{{ renderMarkdownPage(item, sourcePages, markdownPagePaths, documentationImageUrls) }}",
                {
                    item = page,
                    sourcePages = frozenSourcePages,
                    markdownPagePaths = shared.markdownPagePaths,
                    documentationImageUrls = imageUrls,
                }
            )
                :value()
            rewriteLinks(html, file)
        end
    end

    for _, file in ipairs(markdownFiles) do
        if seen[normalizePath(file)] then
            discoverMarkdown(file)
            processed[normalizePath(file)] = true
        end
    end
    if not processed[normalizePath(shared.readmePath)] then discoverMarkdown(shared.readmePath) end
end
-- Source page rendering may now read this route map without adding to it.
sourceRoutesFrozen = true
frozenSourcePages = vibe.freezeTable(sourcePages)
shared.sourcePages = frozenSourcePages

-- Static assets are copied as they are.
write("site.css", vibe.readFile(templateDir .. "site.css"):value())
write("kind-icons.js", vibe.readFile(templateDir .. "kind-icons.js"):value())
write("prism-cpp.min.js", vibe.readFile(templateDir .. "vendor/prism-cpp.min.js"):value())
write("prism-extra-languages.min.js", vibe.readFile(templateDir .. "vendor/prism-extra-languages.min.js"):value())
write("prism-license.txt", vibe.readFile(templateDir .. "vendor/prism-license.txt"):value())
write("cytoscape.min.js", vibe.readFile(templateDir .. "vendor/cytoscape-3.35.0.min.js"):value())
write("cytoscape-license.txt", vibe.readFile(templateDir .. "vendor/cytoscape-license.txt"):value())
write("relationships.js", vibe.readFile(templateDir .. "relationships.js"):value())
write("graph-search.js", vibe.readFile(templateDir .. "graph-search.js"):value())
write("relationships.html", vibe.readFile(templateDir .. "relationships.html"):value())
write("usage.html", vibe.readFile(templateDir .. "usage.html"):value())
write("usage.js", vibe.readFile(templateDir .. "usage.js"):value())
write("function-paths.html", vibe.readFile(templateDir .. "function-paths.html"):value())
write("function-paths.js", vibe.readFile(templateDir .. "function-paths.js"):value())
write("callgraph-details.js", vibe.readFile(templateDir .. "callgraph-details.js"):value())
write("inline-callgraph.js", vibe.readFile(templateDir .. "inline-callgraph.js"):value())
write("namespace-map.js", vibe.readFile(templateDir .. "namespace-map.js"):value())
write("namespace-map.html", vibe.readFile(templateDir .. "namespace-map.html"):value())
write("code-highlighting.js", vibe.readFile(templateDir .. "code-highlighting.js"):value())
write("entity.css", vibe.readFile(templateDir .. "entity.css"):value())
-- Source pages render in parallel and are written before the reference pages.
timedStatus("Preparing source pages")
local sourceJobs, sourceIncludes = {}, {}
for _, source in ipairs(sourceFiles) do
    local contents = vibe.readFile(source.file)
    if contents:has_error() then vibe.fatal(contents:error()) end
    local job = sourceData(source.file, contents:value(), source.url)
    sourceIncludes[normalizePath(source.file)] = job.includes
    sourceJobs[#sourceJobs + 1] = job
end
timedStatus(string.format("Rendering %d source pages", #sourceJobs))
local sourcePagesHtml = vibe.renderTemplatesParallel(templateDir .. "source.html", sourceJobs)
if sourcePagesHtml:has_error() then vibe.fatal(sourcePagesHtml:error()) end
sourcePagesHtml = sourcePagesHtml:value()
for index, source in ipairs(sourceFiles) do
    write(source.url, addScripts("source", sourcePagesHtml[index], sourceJobs[index].rootPrefix))
end
timedStatus(string.format("Writing %d source pages and assets", #pendingWrites))
local sourceWriteResult = vibe.writeFilesParallel(pendingWrites)
if sourceWriteResult:has_error() then vibe.fatal(sourceWriteResult:error()) end
pendingWrites = {}
timedStatus("Preparing reference page data")
-- File pages list the entities declared in the file and its include relationships.
local fileOverviews = {}
for _, file in ipairs(context.files) do
    local path = normalizePath(file.name)
    fileOverviews[path] = {
        item = file,
        title = relativeFile(file.name),
        sourceUrl = sourcePages[path],
        entries = {},
        includes = {},
        includedBy = {},
        seen = {},
    }
end

-- List item on the page of every file it is declared in, once per kind, name, and URL.
local function addFileEntry(item, kind, url, label)
    if not url or not item.name or item.name == "" then return end
    for _, location in ipairs(item.locations or empty) do
        local overview = fileOverviews[normalizePath(location.file)]
        if overview then
            local key = kind .. "\0" .. item.name .. "\0" .. url
            if not overview.seen[key] then
                overview.entries[#overview.entries + 1] = {
                    kind = kind,
                    name = label or displayName(item.name),
                    url = url,
                }
                overview.seen[key] = true
            end
        end
    end
end

for _, record in ipairs(records) do
    addFileEntry(record.item, record.kind, record.url)
end
for index, namespace in ipairs(context.namespaces) do
    addFileEntry(namespace, "namespace", links:url(namespace))
end
for index, concept in ipairs(context.concepts) do
    addFileEntry(concept, "concept", links:url(concept))
end
for _, category in ipairs({
    { "typeAliases", "alias" },
    { "enums", "enum" },
    { "variables", "variable" },
    { "macros", "macro" },
    { "modules", "module" },
}) do
    for _, item in ipairs(context[category[1]] or empty) do
        addFileEntry(item, category[2], links:url(item))
    end
end
for _, item in ipairs(context.functions) do
    local url = links:url(item)
    addFileEntry(item, "function", url)
end
for owner, members in sortedPairs(membersByOwner) do
    local url = recordUrls[owner]
    if url then
        for index, member in ipairs(members) do
            addFileEntry(
                member,
                "member function",
                links:url(member),
                displayName(owner .. "::" .. shortName(member.name))
            )
        end
    end
end
-- Index file paths by every path suffix, so an #include can resolve by its written path.
local includeCandidates = {}
for path, overview in sortedPairs(fileOverviews) do
    local suffix = overview.title
    while suffix do
        includeCandidates[suffix] = includeCandidates[suffix] or {}
        includeCandidates[suffix][#includeCandidates[suffix] + 1] = path
        suffix = suffix:match("^[^/]+/(.+)$")
    end
end

-- Resolve an include to a file page: relative to the includer for quoted includes, else by unique suffix.
local function resolveInclude(fromPath, target, quoted)
    local candidate = quoted and normalizePath(fromPath:match("^(.*)/[^/]+$") .. "/" .. target)
    if candidate and fileOverviews[candidate] then return candidate end
    local matches = includeCandidates[target] or empty
    return #matches == 1 and matches[1] or nil
end

for path, overview in sortedPairs(fileOverviews) do
    for _, include in ipairs(sourceIncludes[path] or empty) do
        local resolved = resolveInclude(path, include.target, include.quote == "\"")
        overview.includes[#overview.includes + 1] = {
            name = include.target,
            url = resolved and fileUrls[resolved] or "",
        }
        if resolved then
            fileOverviews[resolved].includedBy[#fileOverviews[resolved].includedBy + 1] = {
                name = overview.title,
                url = fileUrls[path],
            }
        end
    end
end
for path, overview in sortedPairs(fileOverviews) do
    table.sort(overview.entries, function(a, b) return a.kind == b.kind and a.name < b.name or a.kind < b.kind end)
    table.sort(overview.includedBy, function(a, b) return a.name < b.name end)
    overview.sourcePages = frozenSourcePages
    overview.documentationImageUrls = imageUrls
end
-- Topics come from Doxygen groups: @defgroup, @addtogroup, @weakgroup, @ingroup, and @{ ... @} ranges.
local topics, commentsByFile = {}, {}
local explicitTopics, ownerTopics, groupIntervals = {}, {}, {}

-- Find or create a topic.
local function topic(id, title)
    if not topics[id] then topics[id] = { id = id, title = id, entries = {}, seen = {}, parents = {} } end
    if title and title ~= "" then topics[id].title = title end
    return topics[id]
end

-- Trim a group title and drop any comment closer.
local function cleanTitle(value)
    return (value or ""):gsub("%s*%*/.*$", ""):gsub("%s*%*%s*$", ""):gsub("^%s+", ""):gsub("%s+$", "")
end

-- Read the group commands in a comment: groups it defines, groups it joins, and its @name.
local function commentCommands(text)
    local normalized = text:gsub("\\", "@")
    local definitions, memberships = {}, {}
    for _, command in ipairs({ "defgroup", "addtogroup", "weakgroup" }) do
        for id, title in normalized:gmatch("@" .. command .. "%s+([%w_%-]+)%s*([^\r\n]*)") do
            definitions[#definitions + 1] = id
            local group = topic(id, cleanTitle(title))
            if not group.description then
                local prose = {}
                for line in normalized:gmatch("[^\r\n]+") do
                    line = cleanTitle(line:gsub("^%s*[/!%*]+%s*", ""))
                    if line ~= "" and not line:match("^@[%w_]+") then prose[#prose + 1] = line end
                end
                if #prose > 0 then group.description = table.concat(prose, "\n") end
            end
        end
    end
    for line in normalized:gmatch("@ingroup%s+([^\r\n]*)") do
        line = cleanTitle(line)
        for id in line:gmatch("[%w_%-]+") do
            topic(id)
            memberships[#memberships + 1] = id
        end
    end
    local name = normalized:match("@name%s+([^\r\n]*)")
    return definitions, memberships, cleanTitle(name), normalized
end

-- A key identifying a location by file and byte.
local function locationKey(location)
    if not location or not location.file or not location.start then return nil end
    return normalizePath(location.file) .. "\0" .. location.start.byte
end

-- A comment either defines groups (its @ingroup then names their parents) or puts the next entity in groups.
for _, comment in ipairs(context.comments) do
    local path = normalizePath(comment.location.file)
    commentsByFile[path] = commentsByFile[path] or {}
    commentsByFile[path][#commentsByFile[path] + 1] = comment
    local definitions, memberships = commentCommands(comment.text)
    if #definitions > 0 then
        for _, id in ipairs(definitions) do
            topics[id].parents = memberships
        end
    elseif #memberships > 0 then
        explicitTopics[locationKey(comment.location)] = memberships
        if comment.ownerLocation then ownerTopics[locationKey(comment.ownerLocation)] = memberships end
    end
end
-- Turn @{ ... @} pairs into byte ranges; everything declared inside joins the groups opened there.
for path, comments in sortedPairs(commentsByFile) do
    table.sort(comments, function(a, b) return a.location.start.byte < b.location.start.byte end)
    local pending, active = nil, {}
    for _, comment in ipairs(comments) do
        local definitions, memberships, _, normalized = commentCommands(comment.text)
        if #definitions > 0 then pending = definitions end
        if normalized:find("@{", 1, true) then
            local ids = #definitions > 0 and definitions or #memberships > 0 and memberships or pending
            active[#active + 1] = { ids = ids, start = comment.location["end"].byte }
            pending = nil
        end
        if normalized:find("@}", 1, true) and #active > 0 then
            local opened = table.remove(active)
            if opened.ids then
                groupIntervals[#groupIntervals + 1] = {
                    file = path,
                    start = opened.start,
                    finish = comment.location.start.byte,
                    ids = opened.ids,
                }
            end
        end
    end
end
-- A member group's title is the @name of the comment just before it.
for _, members in sortedPairs(membersByOwner) do
    local named = {}
    for _, member in ipairs(members) do
        local range = member.memberGroupLocation
        if range then
            local key = locationKey(range)
            if not named[key] then
                local previous
                for _, comment in ipairs(commentsByFile[normalizePath(range.file)] or empty) do
                    if comment.location["end"].byte <= range.start.byte then
                        previous = comment
                    else
                        break
                    end
                end
                if previous then
                    local _, _, title = commentCommands(previous.text)
                    if title ~= "" then member.siteGroupTitle = title end
                end
                named[key] = true
            end
        end
    end
end
-- Record pages list constructors, destructors, assignment, static, and other members in that order.
local memberIndicesByOwner = {}
for owner, members in sortedPairs(membersByOwner) do
    local groups = { {}, {}, {}, {}, {} }
    memberIndicesByOwner[owner] = groups
    for index, member in ipairs(members) do
        local group = member.isConstructor and 1
            or member.isDestructor and 2
            or shortName(member.name) == "operator=" and 3
            or member.isStatic and 4
            or 5
        groups[group][#groups[group] + 1] = index - 1
    end
end
local orderedMemberIndicesByOwner = {}
local memberGroupTitles = {
    "Constructors and destructors",
    "Constructors and destructors",
    "Special member functions",
    "Static functions",
    "Other member functions",
}
for owner, groups in sortedPairs(memberIndicesByOwner) do
    local ordered = {}
    local members = membersByOwner[owner]
    orderedMemberIndicesByOwner[owner] = ordered
    for group, indices in ipairs(groups) do
        if #indices > 0 then
            local firstMember = members[indices[1] + 1]
            if group ~= 2 or #groups[1] == 0 then firstMember.siteMemberCategoryTitle = memberGroupTitles[group] end
            for _, index in ipairs(indices) do
                local member = members[index + 1]
                member.siteMemberCategory = group < 4 and "special" or "other"
                ordered[#ordered + 1] = index
            end
        end
    end
end
-- Give each topic a page and link it to its parent topics.
local topicIds = {}
for id in pairs(topics) do
    topicIds[#topicIds + 1] = id
end
table.sort(topicIds)
for _, id in ipairs(topicIds) do
    topics[id].url = route("topic:" .. id, "topic::" .. topics[id].title, "topic")
end
for _, id in ipairs(topicIds) do
    topics[id].children = {}
end
for _, id in ipairs(topicIds) do
    for _, parent in ipairs(topics[id].parents) do
        if topics[parent] then
            topics[parent].children[#topics[parent].children + 1] = {
                name = topics[id].title,
                url = topics[id].url,
            }
        end
    end
end

-- Add an entity to its topics: from its own comment's @ingroup, its owner's comment, or an enclosing @{ ... @} range.
local function addTopicEntry(item, kind, url)
    if not item.name or item.name == "" or not url then return end
    local ids = item.documentation and explicitTopics[locationKey(item.documentation.location)]
    if not ids then
        for _, range in ipairs(item.locations or empty) do
            ids = ownerTopics[locationKey(range)]
            if ids then break end
        end
    end
    if not ids then
        for _, range in ipairs(item.locations or empty) do
            for _, interval in ipairs(groupIntervals) do
                if
                    interval.file == normalizePath(range.file)
                    and range.start.byte >= interval.start
                    and range.start.byte < interval.finish
                then
                    ids = interval.ids
                    break
                end
            end
            if ids then break end
        end
    end
    for _, id in ipairs(ids or empty) do
        local group = topic(id)
        local key = kind .. "\0" .. item.name .. "\0" .. url
        if not group.seen[key] then
            group.entries[#group.entries + 1] = {
                kind = kind,
                name = kind == "file" and relativeFile(item.name) or displayName(item.name),
                url = url,
            }
            group.seen[key] = true
        end
        item.siteTopics = item.siteTopics or {}
        if not item.siteTopics[id] then item.siteTopics[id] = { name = group.title, url = group.url } end
    end
end

for _, record in ipairs(records) do
    addTopicEntry(record.item, record.kind, record.url)
end
for index, namespace in ipairs(context.namespaces) do
    addTopicEntry(namespace, "namespace", links:url(namespace))
end
for index, concept in ipairs(context.concepts) do
    addTopicEntry(concept, "concept", links:url(concept))
end
for _, item in ipairs(context.functions) do
    local url = links:url(item)
    addTopicEntry(item, "function", url)
end
for _, category in ipairs({
    { "typeAliases", "alias" },
    { "enums", "enum" },
    { "variables", "variable" },
    { "macros", "macro" },
    { "files", "file" },
    { "modules", "module" },
}) do
    for _, item in ipairs(context[category[1]] or empty) do
        addTopicEntry(item, category[2], links:url(item))
    end
end
for owner, members in sortedPairs(membersByOwner) do
    local url = recordUrls[owner]
    if url then
        for index, member in ipairs(members) do
            addTopicEntry(member, "member function", links:url(member))
        end
    end
end

-- The topics an item belongs to, sorted by title.
local function topicLinks(item)
    local links = {}
    for _, link in sortedPairs(item.siteTopics or empty) do
        links[#links + 1] = link
    end
    table.sort(links, function(a, b) return a.name < b.name end)
    return links
end

-- Concept pages list the entities that use the concept in their template parameters, constraints, or types.
local conceptByName, conceptUsers, conceptUserSeen = {}, {}, {}
for _, concept in ipairs(context.concepts) do
    conceptByName[concept.name] = concept
end

-- Resolve a name to a concept, searching outward from scope.
local function referencedConcept(token, scope) return indexedType(token, scope, conceptByName) end

-- Record item as a user of every concept its declaration names.
local function indexConceptUses(kind, item)
    local url = links:url(item)
    if not url or not item.name or item.name == "" then return end
    local scope = item.className and item.className ~= "" and item.className or containingNamespace(item.name)

    local function addText(value)
        if type(value) ~= "string" then return end
        for token in value:gmatch("[%a_][%w_:]*") do
            local concept = referencedConcept(token, scope)
            if concept and concept.name ~= item.name then
                local seen = conceptUserSeen[concept.name] or {}
                conceptUserSeen[concept.name] = seen
                if not seen[url] then
                    seen[url] = true
                    local signature = ""
                    if kind == "function" or kind == "member function" then
                        local types = {}
                        for _, parameter in ipairs(item.parameters or empty) do
                            types[#types + 1] = parameter.type
                        end
                        signature = "(" .. table.concat(types, ", ") .. ")"
                    end
                    conceptUsers[concept.name] = conceptUsers[concept.name] or {}
                    conceptUsers[concept.name][#conceptUsers[concept.name] + 1] = {
                        kind = kind,
                        name = displayName(item.name),
                        signature = signature,
                        url = url,
                    }
                end
            end
        end
    end

    local function templateParameters(parameters)
        for _, parameter in ipairs(parameters or empty) do
            addText(parameter.type)
            addText(parameter.qualifier)
            addText(parameter.defaultValue)
            templateParameters(parameter.templateParameters)
        end
    end

    templateParameters(item.templateParameters)
    for _, clause in ipairs(item.requiresClauses or empty) do
        addText(clause)
    end
    for _, parameter in ipairs(item.parameters or empty) do
        addText(parameter.type)
    end
    addText(item.returnType)
    addText(item.targetType)
    if kind == "concept" then addText(item.constraint) end
end

for _, concept in ipairs(context.concepts) do
    indexConceptUses("concept", concept)
end
for _, record in ipairs(records) do
    indexConceptUses(record.kind, record.item)
end
for _, item in ipairs(context.functions) do
    indexConceptUses("function", item)
end
for _, item in ipairs(context.memberFunctions) do
    indexConceptUses("member function", item)
end
for _, item in ipairs(context.typeAliases) do
    indexConceptUses("alias", item)
end
for _, item in ipairs(context.variables) do
    indexConceptUses("variable", item)
end
for _, users in sortedPairs(conceptUsers) do
    table.sort(users, function(a, b)
        if a.name ~= b.name then return a.name < b.name end
        if a.signature ~= b.signature then return a.signature < b.signature end
        return a.url < b.url
    end)
end
-- Assign every listing route now.
for _, category in ipairs(categories) do
    for index in ipairs(category.items) do
        filename(category.key, index)
    end
end
-- Rendered pages only look up these already assigned destinations.
routes.frozen = true
timedStatus("Rendering file overview pages")
for path, overview in sortedPairs(fileOverviews) do
    overview.topicLinks = topicLinks(overview.item)
    write(fileUrls[path], rewriteLinks(render("file", overview), path))
end
timedStatus("Rendering global symbol pages")
for _, symbol in ipairs(globalSymbols) do
    local item = symbol.item
    local html = render("symbol", {
        item = item,
        kind = symbol.kind,
        sourcePages = frozenSourcePages,
        typeDeclarations = frozenTypeDeclarations,
        documentationImageUrls = imageUrls,
        topicLinks = topicLinks(item),
        compileTimeConstructs = compileTimeConstructs(item),
    })
    write(symbol.url, rewriteLinks(html, item.locations and item.locations[1] and item.locations[1].file))
end

-- One page per page, record, namespace, and concept, then the listing page for each category.
timedStatus("Rendering entity and listing pages")
local overview = { categories = {} }
for _, category in ipairs(categories) do
    overview.categories[#overview.categories + 1] = {
        title = category.title,
        url = category.key .. ".html",
        count = #category.items,
    }
    local blockVariables =
        { class = "class", struct = "struct", union = "un", namespaces = "namespace", concepts = "definition" }
    local entries = {}
    for index, item in ipairs(category.items) do
        local entity = category.key == "classes" and item.item or item
        local kind = category.key == "classes" and item.kind or category.key
        local title = category.key == "pages" and entity.title or entity.name
        if title == "" then title = kind == "union" and "Anonymous union" or "Untitled" end
        local url = filename(category.key, index)
        entries[#entries + 1] = { name = displayName(title), url = url, kind = kind }
        local detail = {
            title = title,
            pageTitle = category.key == "classes" and shortName(title) or title,
            item = entity,
            kind = kind,
            sourcePages = frozenSourcePages,
            markdownPagePaths = shared.markdownPagePaths,
            documentationImageUrls = imageUrls,
            memberFunctions = empty,
            variables = empty,
            typeDeclarations = frozenTypeDeclarations,
            topicLinks = topicLinks(entity),
            compileTimeConstructs = compileTimeConstructs(entity),
        }
        if category.key == "classes" then
            detail.members = membersByOwner[entity.name] or empty
            detail.fields = fieldsByOwner[entity.name] or empty
            detail.nestedRecords = nestedByOwner[entity.name] or empty
            detail.recordContents = recordContents[entity.name] or { aliases = empty, enums = empty, fields = empty }
            if kind == "union" and entity.name == "" then
                detail.fields = anonymousUnionFields[rangeKey(entity.locations[1])] or empty
                detail.recordContents = { aliases = empty, enums = empty, fields = detail.fields }
            end
            detail.declarations = detail.recordContents
            detail.declarations.hasValues = hasConstantValues(detail.declarations.fields)
            detail.memberFunctions = detail.members
            detail.variables = detail.fields
            detail.inherited = inheritedMembers(item)
        elseif category.key == "namespaces" then
            detail.contents = namespaceContents[entity.name]
            detail.declarations = {
                aliases = detail.contents.aliases,
                enums = detail.contents.enums,
                fields = detail.contents.variables,
                hasValues = hasConstantValues(detail.contents.variables),
            }
        elseif category.key == "concepts" then
            detail.conceptUsers = conceptUsers[entity.name] or empty
        end
        local template = category.key == "pages" and "detail" or "entity"
        if template == "entity" then
            -- Every include copies the variables a template sets, but not this data, so the item is passed under
            -- the name its block uses. Setting it in the template would copy the whole record for each member.
            detail[blockVariables[kind]] = entity
            if kind == "class" or kind == "struct" or kind == "union" then
                detail.memberIndicesByOwner = { [entity.name] = orderedMemberIndicesByOwner[entity.name] or empty }
            end
            detail.documentationSourcePages = frozenSourcePages
            detail.reportImageUrls = imageUrls
        end
        local origin = entity.location and entity.location.file
            or entity.locations and entity.locations[1] and entity.locations[1].file
        write(url, rewriteLinks(render(template, detail), origin))
    end
    local rows = category.key == "classes" and classRows
        or category.key == "namespaces" and namespaceRows
        or category.key == "concepts" and conceptRows
        or nil
    local listing = {
        title = category.title,
        entries = entries,
        rows = rows,
        indexUrl = category.key ~= "pages" and (category.key .. "-index.html") or nil,
        mapUrl = category.key == "namespaces" and "namespace-map.html" or "",
        sourcePages = frozenSourcePages,
        documentationImageUrls = imageUrls,
        introduction = category.key == "namespaces" and "Here are the namespaces with brief descriptions:"
            or "Here are the concepts and the namespaces they are in, with brief descriptions:",
    }
    local html = render(category.key == "classes" and "classes" or rows and "hierarchy" or "listing", listing)
    write(category.key .. ".html", rewriteLinks(html))
end
timedStatus("Building search indexes")
local symbolCategories = {
    { title = "Functions", kind = "function", key = "functions" },
    { title = "Variables", kind = "variable", key = "variables" },
    { title = "Type aliases", kind = "alias", key = "aliases", source = "typeAliases" },
    { title = "Enumerations", kind = "enum", key = "enums" },
    { title = "Macros", kind = "macro", key = "macros" },
    { title = "Files", kind = "file", key = "files" },
    { title = "Modules", kind = "module", key = "modules" },
}
local indexCategories = {
    { key = "classes", title = "Classes", items = records },
    { key = "namespaces", title = "Namespaces", items = context.namespaces },
    { key = "concepts", title = "Concepts", items = context.concepts },
}
local searchEntries = {}

-- Parameter types and qualifiers, used to tell overloads apart in search results.
local function callableSignature(item)
    local types = {}
    for _, parameter in ipairs(item.parameters or empty) do
        types[#types + 1] = parameter.type
    end
    local signature = "(" .. table.concat(types, ", ") .. ")"
    if item.isConst then signature = signature .. " const" end
    if item.refQualifier and item.refQualifier ~= "" then signature = signature .. " " .. item.refQualifier end
    return signature
end

-- Add an entry to the search index.
local function addSearch(kind, name, url, detail)
    if name and name ~= "" then
        searchEntries[#searchEntries + 1] = {
            kind = kind,
            name = kind == "file" and relativeFile(name) or displayName(name),
            short = kind == "file" and (name:match("[^/]+$") or name) or shortName(name),
            url = url,
            detail = detail or "",
        }
    end
end

-- Alphabetical indexes group entries under "#" or a letter.
local indexLetters = { "#" }
for code = string.byte("A"), string.byte("Z") do
    indexLetters[#indexLetters + 1] = string.char(code)
end
for _, category in ipairs(indexCategories) do
    local groupsByLetter, groups = {}, {}
    for _, letter in ipairs(indexLetters) do
        local group = { letter = letter, entries = {}, anchor = letter == "#" and "other" or letter:lower() }
        groups[#groups + 1] = group
        groupsByLetter[letter] = group
    end
    for index, value in ipairs(category.items) do
        local item = category.key == "classes" and value.item or value
        local name = item.name
        local label = name ~= "" and displayName(shortName(name)) or "Anonymous union"
        local letter = label:sub(1, 1):upper()
        if not groupsByLetter[letter] then letter = "#" end
        local url = filename(category.key, index)
        local entries = groupsByLetter[letter].entries
        entries[#entries + 1] = {
            label = label,
            name = name,
            url = url,
            kind = category.key == "classes" and value.kind or category.key:sub(1, -2),
        }
        addSearch(category.key == "classes" and value.kind or category.key:sub(1, -2), name, url)
    end
    local visible = {}
    for _, group in ipairs(groups) do
        if #group.entries > 0 then
            table.sort(group.entries, function(a, b)
                local first, second = a.label:lower(), b.label:lower()
                return first == second and a.name < b.name or first < second
            end)
            visible[#visible + 1] = group
        end
    end
    write(
        category.key .. "-index.html",
        render("alphabetical", {
            title = category.title .. " index",
            listingUrl = category.key .. ".html",
            groups = visible,
        })
    )
end
write(
    "indexes.html",
    render("listing", {
        title = "Alphabetical indexes",
        entries = {
            { name = "Classes", url = "classes-index.html" },
            { name = "Namespaces", url = "namespaces-index.html" },
            { name = "Concepts", url = "concepts-index.html" },
        },
    })
)
for index, page in ipairs(context.pages) do
    addSearch("page", page.title, filename("pages", index))
end
for _, symbol in ipairs(globalSymbols) do
    addSearch(
        symbol.kind,
        symbol.item.name,
        symbol.url,
        symbol.kind == "function" and callableSignature(symbol.item) or ""
    )
end
for _, functionItem in ipairs(context.functions) do
    local url = namespaceUrls[containingNamespace(functionItem.name)]
    if url then
        addSearch(
            "function",
            functionItem.name,
            url .. "#function-" .. functionItem.siteAnchor,
            callableSignature(functionItem)
        )
    end
end
local indexedMembers = {}
for owner, members in sortedPairs(membersByOwner) do
    local url = recordUrls[owner]
    if url then
        for index, member in ipairs(members) do
            addSearch("member function", member.name, links:url(member), callableSignature(member))
            indexedMembers[member] = true
        end
    end
end
for _, member in ipairs(context.memberFunctions) do
    if not indexedMembers[member] then
        local url = sourceLocation(member.locations and member.locations[1])
        if url then addSearch("member function", member.name, url, callableSignature(member)) end
    end
end
for _, id in ipairs(topicIds) do
    addSearch("topic", topics[id].title, topics[id].url)
end
for _, category in ipairs(symbolCategories) do
    if category.kind ~= "function" then
        for _, item in ipairs(context[category.source or category.key] or empty) do
            local target = links:url(item)
            if target and not target:match("^symbols%-") then addSearch(category.kind, item.name, target) end
        end
    end
end

-- Quote a value as a JavaScript string literal, safe inside a <script> file.
local function jsString(value)
    return "\""
        .. value
            :gsub("\\", "\\\\")
            :gsub("\"", "\\\"")
            :gsub("\r", "\\r")
            :gsub("\n", "\\n")
            :gsub("\226\128\168", "\\u2028")
            :gsub("\226\128\169", "\\u2029")
        .. "\""
end

-- The search index and graph data are written as JavaScript files the site scripts load.
table.sort(searchEntries, function(a, b)
    if a.kind ~= b.kind then return a.kind < b.kind end
    if a.name ~= b.name then return a.name < b.name end
    if a.url ~= b.url then return a.url < b.url end
    return a.detail < b.detail
end)
local searchLines = { "window.VIBE_SEARCH_INDEX = [" }
for _, entry in ipairs(searchEntries) do
    searchLines[#searchLines + 1] = "{"
        .. "name:"
        .. jsString(entry.name)
        .. ",short:"
        .. jsString(entry.short)
        .. ",kind:"
        .. jsString(entry.kind)
        .. ",detail:"
        .. jsString(entry.detail)
        .. ",url:"
        .. jsString(entry.url)
        .. "},"
end
searchLines[#searchLines + 1] = "];"
write("search-index.js", table.concat(searchLines, "\n"))
timedStatus("Building inheritance graph")
-- Inheritance graph: documented records and their documented bases.
local graphLines = { "window.VIBE_RELATIONSHIPS = {nodes:[" }
local graphRecords = {}
for _, record in ipairs(records) do
    if record.name ~= "" then graphRecords[#graphRecords + 1] = record end
end
table.sort(graphRecords, function(a, b) return a.name < b.name end)
for _, record in ipairs(graphRecords) do
    graphLines[#graphLines + 1] = "{data:{id:"
        .. jsString(record.name)
        .. ",label:"
        .. jsString(displayName(shortName(record.name)))
        .. ",name:"
        .. jsString(record.name)
        .. ",kind:"
        .. jsString(record.kind)
        .. ",abstract:"
        .. tostring(record.item.isAbstract or false)
        .. ",url:"
        .. jsString(recordUrls[record.name])
        .. "}},"
end
graphLines[#graphLines + 1] = "],edges:["
for _, record in ipairs(graphRecords) do
    for index, base in ipairs(record.item.bases or empty) do
        local parent = base.qualifiedName ~= "" and base.qualifiedName or base.type
        if recordUrls[parent] then
            graphLines[#graphLines + 1] = "{data:{id:"
                .. jsString(record.name .. "#base-" .. index)
                .. ",source:"
                .. jsString(parent)
                .. ",target:"
                .. jsString(record.name)
                .. ",access:"
                .. jsString(base.access)
                .. ",isVirtual:"
                .. tostring(base.isVirtual or false)
                .. ",type:"
                .. jsString(base.type)
                .. ",url:"
                .. jsString(sourceLocation(base.location) or "")
                .. "}},"
        end
    end
end
graphLines[#graphLines + 1] = "]};"
write("relationships-data.js", table.concat(graphLines, "\n"))
-- Store only direct links. The browser expands paths to the chosen depth.
timedStatus("Building type usage graph")
-- Usage graph: a record uses another when its fields, member signatures, or member calls name it.
local usageLines = { "window.VIBE_USAGE = {nodes:[" }
for _, record in ipairs(graphRecords) do
    usageLines[#usageLines + 1] = "{data:{id:"
        .. jsString(record.name)
        .. ",label:"
        .. jsString(displayName(shortName(record.name)))
        .. ",name:"
        .. jsString(record.name)
        .. ",kind:"
        .. jsString(record.kind)
        .. ",url:"
        .. jsString(recordUrls[record.name])
        .. "}},"
end
usageLines[#usageLines + 1] = "],edges:["
local usageEdges = {}

-- Retain each distinct declaration or call that explains a class usage link.
local function addUsageReason(owner, target, reason, url)
    if owner == target or not recordUrls[owner] or not recordUrls[target] then return end
    local key = owner .. "->" .. target
    local edge = usageEdges[key]
    if not edge then
        edge = { source = owner, target = target, reasons = {}, seen = {} }
        usageEdges[key] = edge
    end
    local reasonKey = reason .. "\0" .. (url or "")
    if edge.seen[reasonKey] then return end
    edge.seen[reasonKey] = true
    edge.reasons[#edge.reasons + 1] = { text = reason, url = url or "" }
end

-- Add a usage reason for each record named in type_text.
local function addUsage(owner, typeText, reason, url)
    if not recordUrls[owner] or type(typeText) ~= "string" then return end
    for word in typeText:gmatch("[%a_][%w_:]*") do
        local target = indexedType(word, owner, reflectedRecords)
        if target then addUsageReason(owner, target.name, reason, url) end
    end
end

for _, field in ipairs(context.variables) do
    addUsage(
        field.className,
        field.type,
        "Field " .. field.name .. ": " .. (field.type or ""),
        sourceLocation(field.locations and field.locations[1] or field.location)
    )
end
for _, member in ipairs(context.memberFunctions) do
    local url = sourceLocation(member.locations and member.locations[1] or member.location)
    addUsage(
        member.className,
        member.returnType,
        "Return type of " .. member.name .. ": " .. (member.returnType or ""),
        url
    )
    for _, parameter in ipairs(member.parameters or empty) do
        addUsage(
            member.className,
            parameter.type,
            "Parameter of " .. member.name .. ": " .. (parameter.type or ""),
            url
        )
    end
end
timedStatus("Building call graph")
-- Call graph: every documented function and member function is a node; calls are resolved to edges.
local callableNodes = {}
local constructorsByRecord = {}

-- Add a callable node with its source ranges for native target matching.
local function addCallable(id, name, url, item)
    if not url then return end
    local macro = shortName(name)
    if
        name == item.name
        and (macro == "TEST" or macro == "TEST_F" or macro == "TEST_P" or macro == "TYPED_TEST")
        and #(item.parameters or empty) == 2
    then
        local suite = item.parameters[1].type or ""
        local case = item.parameters[2].type or ""
        if suite:match("^[%a_][%w_:]*$") and case:match("^[%a_][%w_]*$") then
            name = suite .. "." .. case
            url = sourceLocation(item.locations and item.locations[1]) or url
        end
    end
    local hasCallgraph = false
    for _, tag in ipairs(item.documentation and item.documentation.tags or empty) do
        if tag.kind == "callgraph" then hasCallgraph = true end
    end
    local callable = {
        id = id,
        name = name,
        url = url,
        locations = item.locations or empty,
        calls = item.calls or empty,
        identityKey = item.identityKey,
        hasCallgraph = hasCallgraph,
    }
    callableNodes[#callableNodes + 1] = callable
    return callable
end

for _, item in ipairs(context.functions) do
    addCallable("function:" .. item.siteAnchor, item.name, links:url(item), item)
end
for owner, members in sortedPairs(membersByOwner) do
    for _, item in ipairs(members) do
        local callable = addCallable(
            "member:" .. owner .. ":" .. item.siteAnchor,
            owner .. "::" .. item.name,
            recordUrls[owner] and (recordUrls[owner] .. "#member-" .. item.siteAnchor),
            item
        )
        if callable and item.isConstructor then
            local parameters = item.parameters or empty
            local required = 0
            for _, parameter in ipairs(parameters) do
                if parameter.defaultValue == "" then required = required + 1 end
            end
            constructorsByRecord[owner] = constructorsByRecord[owner] or {}
            constructorsByRecord[owner][#constructorsByRecord[owner] + 1] = {
                callable = callable,
                required = required,
                maximum = #parameters,
            }
        end
    end
end

local function constructorTarget(owner, argumentCount)
    local match
    for _, candidate in ipairs(constructorsByRecord[owner] or empty) do
        if candidate.required <= argumentCount and argumentCount <= candidate.maximum then
            if match then return nil end
            match = candidate.callable
        end
    end
    return match
end
local pathLines = { "window.VIBE_FUNCTION_PATHS = {nodes:[" }
for _, item in ipairs(callableNodes) do
    pathLines[#pathLines + 1] = "{data:{id:"
        .. jsString(item.id)
        .. ",label:"
        .. jsString(displayName(shortName(item.name)))
        .. ",name:"
        .. jsString(item.name)
        .. ",url:"
        .. jsString(item.url)
        .. "}},"
end
local pathEdges, pathSeen, pathNeighbors, unresolvedCalls = {}, {}, {}, {}
local callableByIdentity = {}
local callableRanges = {}
local absoluteCache = {}
local function graphPath(path)
    local result = absoluteCache[path]
    if not result then
        result = absolutePath(path)
        absoluteCache[path] = result
    end
    return result
end
for _, item in ipairs(callableNodes) do
    if item.identityKey and item.identityKey ~= "" then callableByIdentity[item.identityKey] = item end
    for _, location in ipairs(item.locations or empty) do
        local file = graphPath(location.file)
        callableRanges[file] = callableRanges[file] or {}
        callableRanges[file][#callableRanges[file] + 1] = {
            first = location.start.byte,
            last = location["end"].byte,
            item = item,
        }
    end
end
for _, ranges in pairs(callableRanges) do
    table.sort(ranges, function(a, b) return a.first < b.first end)
    local furthest = 0
    for _, range in ipairs(ranges) do
        furthest = math.max(furthest, range.last)
        range.furthest = furthest
    end
end

local function addPathEdge(caller, target, site)
    local sourceOwner = caller.id:match("^member:(.*):%d+$")
    local targetOwner = target.id:match("^member:(.*):%d+$")
    if sourceOwner and targetOwner then
        addUsageReason(sourceOwner, targetOwner, "Call " .. caller.name .. " → " .. target.name, site and site.url)
    end
    local key = caller.id .. "->" .. target.id
    local edge = pathSeen[key]
    if edge then
        if site then edge.sites[#edge.sites + 1] = site end
        return
    end
    edge = { key = key, caller = caller, target = target, sites = site and { site } or {} }
    pathSeen[key] = edge
    pathNeighbors[caller.id] = pathNeighbors[caller.id] or {}
    pathNeighbors[caller.id][#pathNeighbors[caller.id] + 1] = target.id
    pathEdges[#pathEdges + 1] = edge
end

-- Preserve context per call site: one graph edge may represent several calls with different guards.
local function callSite(file, call, source)
    local flow = project:flowOf(call)
    local conditions = flow and flow:conditionsAt(call) or empty
    local loops = flow and flow:loopsAround(call) or empty
    local guards, seenGuards = {}, {}
    for _, condition in ipairs(conditions) do
        local text = condition.node:text(source):gsub("%s+", " ")
        if #text > 100 then text = text:sub(1, 97) .. "..." end
        local guard = condition.value == false and "not (" .. text .. ")" or text
        if not seenGuards[guard] then
            guards[#guards + 1] = guard
            seenGuards[guard] = true
        end
    end
    local line = call:startPoint().row + 1
    local url = sourcePages[file]
    return {
        file = relativeFile(file),
        line = line,
        url = url and (url .. "#L" .. line) or "",
        conditional = #guards > 0,
        inLoop = #loops > 0,
        guards = guards,
    }
end

-- A source range identifies the function definition that owns a call. The smallest
-- containing range handles functions nested in local classes.
local function callerAt(file, byte)
    local ranges = callableRanges[file]
    local low, high = 1, #ranges
    while low <= high do
        local middle = math.floor((low + high) / 2)
        if ranges[middle].first <= byte then
            low = middle + 1
        else
            high = middle - 1
        end
    end
    local best, width
    for index = high, 1, -1 do
        local range = ranges[index]
        if range.furthest <= byte then break end
        if byte < range.last then
            local size = range.last - range.first
            if not width or size < width then
                best, width = range.item, size
            end
        end
    end
    return best
end

for _, file in ipairs(files) do
    local absolute = graphPath(file)
    if callableRanges[absolute] then
        local source
        for _, match in ipairs(project:query(file, "(call_expression) @call")) do
            local caller = callerAt(absolute, match.call:startByte())
            if caller then
                if not source then source = project:source(file) end
                local resolved = project:callTargets(match.call)
                local linked = false
                if not resolved.ambiguous and #resolved.candidates == 1 then
                    local candidate = resolved.candidates[1]
                    local target = callableByIdentity[candidate.identityKey]
                    if target then
                        addPathEdge(caller, target, callSite(file, match.call, source))
                        linked = true
                    end
                end
                if not linked then
                    -- Most of these are never drawn, so describe them once the reachable callers are known.
                    unresolvedCalls[#unresolvedCalls + 1] = { caller = caller, file = file, call = match.call }
                end
            end
        end
    end
end
-- Construction references are not yet covered by callTargets for declarations
-- such as `Widget widget{args}`. Keep a record node for those references.
local constructionNodes = {}
for _, caller in ipairs(callableNodes) do
    for _, call in ipairs(caller.calls) do
        if call.constructor then
            local name = call.name:gsub("%b<>", ""):match("([%a_][%w_:]*)%s*$")
            if name then
                local record = indexedType(name, scopeName(caller.name), reflectedRecords)
                local qualified = record and record.name
                if qualified and recordUrls[qualified] then
                    local target = constructorTarget(qualified, call.argumentCount)
                    if not target then
                        local id = "construction:" .. qualified
                        if not constructionNodes[id] then
                            constructionNodes[id] = true
                            pathLines[#pathLines + 1] = "{data:{id:"
                                .. jsString(id)
                                .. ",label:"
                                .. jsString(displayName(shortName(qualified)) .. " construction")
                                .. ",name:"
                                .. jsString(qualified)
                                .. ",url:"
                                .. jsString(recordUrls[qualified])
                                .. ",construction:true}},"
                        end
                        target = { id = id }
                    end
                    addPathEdge(caller, target)
                end
            end
        end
    end
end
local reachable, queue = {}, {}
for _, item in ipairs(callableNodes) do
    if item.hasCallgraph then
        reachable[item.id] = true
        queue[#queue + 1] = item.id
    end
end
local cursor = 1
while cursor <= #queue do
    for _, target in ipairs(pathNeighbors[queue[cursor]] or empty) do
        if not reachable[target] then
            reachable[target] = true
            queue[#queue + 1] = target
        end
    end
    cursor = cursor + 1
end
do
    local sourceFile, source
    for _, pending in ipairs(unresolvedCalls) do
        if reachable[pending.caller.id] then
            if pending.file ~= sourceFile then
                sourceFile, source = pending.file, project:source(pending.file)
            end
            local callee = pending.call:childByFieldName("function")
            local label = callee and callee:text(source) or "unknown call"
            local id = "unresolved:" .. pending.caller.id .. ":" .. pending.call:startByte()
            pathLines[#pathLines + 1] = "{data:{id:"
                .. jsString(id)
                .. ",label:"
                .. jsString(label)
                .. ",name:"
                .. jsString(label)
                .. ",unresolved:true}},"
            addPathEdge(pending.caller, { id = id }, callSite(pending.file, pending.call, source))
        end
    end
end
local usageKeys = {}
for key in pairs(usageEdges) do
    usageKeys[#usageKeys + 1] = key
end
table.sort(usageKeys)
for _, key in ipairs(usageKeys) do
    local edge = usageEdges[key]
    local reasons = {}
    for _, reason in ipairs(edge.reasons) do
        reasons[#reasons + 1] = "{text:" .. jsString(reason.text) .. ",url:" .. jsString(reason.url) .. "}"
    end
    usageLines[#usageLines + 1] = "{data:{id:"
        .. jsString(key)
        .. ",source:"
        .. jsString(edge.source)
        .. ",target:"
        .. jsString(edge.target)
        .. ",reasons:["
        .. table.concat(reasons, ",")
        .. "]}},"
end
usageLines[#usageLines + 1] = "]};"
write("usage-data.js", table.concat(usageLines, "\n"))
pathLines[#pathLines + 1] = "],edges:["
for _, edge in ipairs(pathEdges) do
    local siteLines, conditional, loop = {}, 0, 0
    for _, site in ipairs(edge.sites) do
        local guards = {}
        for _, guard in ipairs(site.guards) do
            guards[#guards + 1] = jsString(guard)
        end
        siteLines[#siteLines + 1] = "{file:"
            .. jsString(site.file)
            .. ",line:"
            .. site.line
            .. ",url:"
            .. jsString(site.url)
            .. ",conditional:"
            .. tostring(site.conditional)
            .. ",inLoop:"
            .. tostring(site.inLoop)
            .. ",guards:["
            .. table.concat(guards, ",")
            .. "]}"
        if site.conditional then conditional = conditional + 1 end
        if site.inLoop then loop = loop + 1 end
    end
    pathLines[#pathLines + 1] = "{data:{id:"
        .. jsString(edge.key)
        .. ",source:"
        .. jsString(edge.caller.id)
        .. ",target:"
        .. jsString(edge.target.id)
        .. ",sites:["
        .. table.concat(siteLines, ",")
        .. "],allConditional:"
        .. tostring(#edge.sites > 0 and conditional == #edge.sites)
        .. ",hasLoop:"
        .. tostring(loop > 0)
        .. "}},"
end
pathLines[#pathLines + 1] = "]};"
write("function-paths-data.js", table.concat(pathLines, "\n"))
timedStatus("Building namespace graph")
local namespaceGraph = { "window.VIBE_NAMESPACE_MAP = {nodes:[" }

-- Add an entity to the namespace map, nested under owner.
local function addNamespaceNode(id, name, kind, scope, owner, url)
    if not scope or not namespaceUrls[scope] or not url then return end
    namespaceGraph[#namespaceGraph + 1] = "{data:{id:"
        .. jsString(id)
        .. ",name:"
        .. jsString(name)
        .. ",label:"
        .. jsString(displayName(shortName(name)))
        .. ",kind:"
        .. jsString(kind)
        .. ",namespace:"
        .. jsString(scope)
        .. ",owner:"
        .. jsString(owner or "")
        .. ",url:"
        .. jsString(url)
        .. "}},"
end

-- Namespace map: namespaces, records, concepts, and namespace-level enums, aliases, functions, and variables.
for _, namespace in ipairs(context.namespaces) do
    local parent = scopeName(namespace.name)
    addNamespaceNode(
        "namespace:" .. namespace.name,
        namespace.name,
        "namespace",
        namespace.name,
        namespaceUrls[parent] and ("namespace:" .. parent) or "",
        namespaceUrls[namespace.name]
    )
end
for _, record in ipairs(graphRecords) do
    local scope = containingNamespace(record.name)
    local enclosing = record.item.enclosingRecord
    local parent = enclosing ~= "" and recordUrls[enclosing] and ("record:" .. enclosing)
        or ("namespace:" .. (scope or ""))
    addNamespaceNode("record:" .. record.name, record.name, record.kind, scope, parent, recordUrls[record.name])
end
for index, concept in ipairs(context.concepts) do
    local scope = containingNamespace(concept.name)
    addNamespaceNode(
        "concept:" .. index,
        concept.name,
        "concept",
        scope,
        "namespace:" .. (scope or ""),
        filename("concepts", index)
    )
end
for index, item in ipairs(context.enums) do
    local scope = containingNamespace(item.name)
    if not enclosingRecord(item.name) then
        addNamespaceNode(
            "enum:" .. index,
            item.name,
            "enum",
            scope,
            "namespace:" .. (scope or ""),
            fragmentUrls["enum-" .. item.name]
        )
    end
end
for index, item in ipairs(context.typeAliases) do
    local scope = containingNamespace(item.name)
    if not enclosingRecord(item.name) then
        addNamespaceNode(
            "alias:" .. index,
            item.name,
            "alias",
            scope,
            "namespace:" .. (scope or ""),
            fragmentUrls["alias-" .. item.name]
        )
    end
end
for index, item in ipairs(context.functions) do
    local scope = containingNamespace(item.name)
    addNamespaceNode("function:" .. index, item.name, "function", scope, "namespace:" .. (scope or ""), links:url(item))
end
for index, item in ipairs(context.variables) do
    local scope = containingNamespace(item.name)
    if (not item.className or item.className == "") and not enclosingRecord(item.name) then
        addNamespaceNode(
            "variable:" .. index,
            item.name,
            "variable",
            scope,
            "namespace:" .. (scope or ""),
            fragmentUrls["variable-" .. item.name]
        )
    end
end
namespaceGraph[#namespaceGraph + 1] = "],edges:["
for _, record in ipairs(graphRecords) do
    for index, base in ipairs(record.item.bases or empty) do
        local parent = base.qualifiedName ~= "" and base.qualifiedName or base.type
        if recordUrls[parent] then
            namespaceGraph[#namespaceGraph + 1] = "{data:{id:"
                .. jsString("inherit:" .. record.name .. ":" .. index)
                .. ",source:"
                .. jsString("record:" .. parent)
                .. ",target:"
                .. jsString("record:" .. record.name)
                .. ",kind:"
                .. jsString("inheritance")
                .. "}},"
        end
    end
end
for index, item in ipairs(context.typeAliases) do
    if recordUrls[item.targetType] and not enclosingRecord(item.name) then
        namespaceGraph[#namespaceGraph + 1] = "{data:{id:"
            .. jsString("alias-target:" .. index)
            .. ",source:"
            .. jsString("record:" .. item.targetType)
            .. ",target:"
            .. jsString("alias:" .. index)
            .. ",kind:"
            .. jsString("alias")
            .. "}},"
    end
end
namespaceGraph[#namespaceGraph + 1] = "]};"
write("namespace-map-data.js", table.concat(namespaceGraph, "\n"))
timedStatus("Building symbol listings")
-- Listing pages for symbols without a page of their own: functions, variables, aliases, enums, macros, files, modules.
write("site.js", vibe.readFile(templateDir .. "site.js"):value())
for _, category in ipairs(symbolCategories) do
    local entries = {}
    for _, symbol in ipairs(globalSymbols) do
        if symbol.kind == category.kind then
            entries[#entries + 1] = {
                name = category.kind == "file" and relativeFile(symbol.item.name) or symbol.item.name,
                url = symbol.url,
            }
        end
    end
    for _, item in ipairs(context[category.source or category.key] or empty) do
        local target = links:url(item)
        if target and not target:match("^symbols%-") then
            entries[#entries + 1] = {
                name = category.kind == "file" and relativeFile(item.name) or item.name,
                url = target,
            }
        end
    end
    table.sort(entries, function(a, b) return a.name < b.name end)
    overview.categories[#overview.categories + 1] = {
        title = category.title,
        url = category.key .. ".html",
        count = #entries,
    }
    write(category.key .. ".html", render("listing", { title = category.title, entries = entries }))
end
-- One page per topic, plus the topic listing.
local topicEntries = {}
for _, id in ipairs(topicIds) do
    local group = topics[id]
    table.sort(group.entries, function(a, b)
        if a.kind ~= b.kind then return a.kind < b.kind end
        return a.name < b.name
    end)
    local parents = {}
    for _, parent in ipairs(group.parents) do
        if topics[parent] and topics[parent].url then
            parents[#parents + 1] = { name = topics[parent].title, url = topics[parent].url }
        end
    end
    group.parentLinks = parents
    group.topicLinks = {}
    for _, link in sortedPairs(group.children) do
        group.topicLinks[#group.topicLinks + 1] = link
    end
    table.sort(group.topicLinks, function(a, b) return a.name < b.name end)
    write(group.url, render("topic", group))
    topicEntries[#topicEntries + 1] = { name = group.title, url = group.url }
end
table.sort(topicEntries, function(a, b) return a.name < b.name end)
write("topics.html", render("listing", { title = "Topics", entries = topicEntries }))
overview.categories[#overview.categories + 1] = {
    title = "Topics",
    url = "topics.html",
    count = #topicEntries,
}
-- The overview page shows the README, reusing its parsed page when the README was scanned.
local readmePath = shared.readmePath
local readme = vibe.readFile(readmePath)
if not readme:has_error() then
    local readmeAbsolute = absolutePath(readmePath)
    for _, page in ipairs(context.pages) do
        local pageFile = page.location and page.location.file
        if pageFile and absolutePath(pageFile) == readmeAbsolute then
            overview.readme = page
            break
        end
    end
    overview.readme = overview.readme
        or {
            id = "index",
            hasUniqueId = true,
            isMarkdown = true,
            location = { file = readmeAbsolute },
            documentation = { description = readme:value() },
        }
    overview.sourcePages = frozenSourcePages
    overview.markdownPagePaths = shared.markdownPagePaths
    overview.documentationImageUrls = imageUrls
end
write("index.html", rewriteLinks(render("index", overview), readmePath))
timedStatus(string.format("Writing %d reference pages and assets", #pendingWrites))
local writeResult = vibe.writeFilesParallel(pendingWrites)
if writeResult:has_error() then vibe.fatal(writeResult:error()) end

-- Remove files the previous build listed in its manifest that this build no longer
-- writes, such as pages of renamed symbols. Files Vibe did not write are left alone.
local manifestPath = output .. "/.generated-files"
local previousManifest = vibe.readFile(manifestPath)
if not previousManifest:has_error() then
    for path in previousManifest:value():gmatch("[^\n]+") do
        if not writtenPaths[path] and path:sub(1, 1) ~= "/" and not path:find("..", 1, true) then
            os.remove(output .. "/" .. path)
            -- Drop directories the removal emptied; os.remove fails on a nonempty one.
            local directory = path:match("^(.*)/[^/]+$")
            while directory and os.remove(output .. "/" .. directory) do
                directory = directory:match("^(.*)/[^/]+$")
            end
        end
    end
end
local manifest = {}
for path in sortedPairs(writtenPaths) do
    manifest[#manifest + 1] = path
end
local manifestResult = vibe.writeFile(manifestPath, table.concat(manifest, "\n") .. "\n")
if manifestResult:has_error() then vibe.fatal(manifestResult:error()) end
finishTiming()
vibe.message(
    "info",
    "Generated " .. #classRows .. " class hierarchy rows and " .. #context.pages .. " authored pages in " .. output
)
return true
