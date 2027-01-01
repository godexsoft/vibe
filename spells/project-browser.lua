-- Explore a C++ project in a full-screen terminal interface: namespaces, classes, functions, concepts, and search.
-- Usage: vibe cast project-browser [paths=src:include] [root_namespace=::project]
-- Tab or 1-5 switch tabs, / searches, arrows move, left and right fold the trees, Ctrl-D and Ctrl-U
-- scroll the details, Enter opens the selection in your editor and comes back, q leaves. Without a terminal it prints a namespace outline;
-- snapshot=WIDTHxHEIGHT [tab=classes] prints one rendered screen instead.
-- Click tabs or rows to select them; click a selected row again to open it. The mouse wheel moves through the list.
assert(vibe, "Vibe Lua API is unavailable")

local args = vibe.args or {}
local tui = vibe.tui
local names = dofile(vibe.spellDir .. "/lib/names.lua")
local signatures = dofile(vibe.spellDir .. "/lib/signatures.lua")
local display = names.displayer(names.root(args.root_namespace or ""))

local codebase = dofile(vibe.spellDir .. "/lib/codebase.lua")
local files = codebase.files(args.paths or "src")
vibe.log.status("Project browser", string.format("Loading %d files", #files))
local project = vibe.project(files, { distributeGroupDocs = true })
if project:has_error() then vibe.log.fatal(project:error()) end
-- Only what the browser shows; converting the rest to Lua takes longer than loading a cached project.
local context = project:value():context({
    categories = {
        "namespaces",
        "classes",
        "structs",
        "unions",
        "functions",
        "concepts",
        "memberFunctions",
        "variables",
        "enums",
        "typeAliases",
        "macros",
    },
})
vibe.log.status("Project browser", "Building the outline")

-- Shared helpers ---------------------------------------------------------------------------

local kKindColors = {
    namespace = "gray",
    class = "cyan",
    struct = "cyan",
    union = "cyan",
    concept = "magenta",
    enum = "yellow",
    alias = "blue",
    variable = "green",
    macro = "red",
    ["function"] = "green",
    method = "green",
}
local kListWidth = 34
local kMaxListed = 40

local cwd = (os.getenv("PWD") or ".") .. "/"

-- Prefer a header location, where the declaration and its documentation usually live.
local function location(item)
    local candidates = item.locations or (item.location and { item.location }) or {}
    for _, candidate in ipairs(candidates) do
        if candidate.file and candidate.file:match("%.h[hpx]*$") then return candidate end
    end
    return candidates[1]
end

-- "file:line" relative to the working directory, or nil when the item has no location.
local function where(item)
    local at = location(item)
    if not at or not at.file then return nil end
    local file = at.file:sub(1, #cwd) == cwd and at.file:sub(#cwd + 1) or at.file
    return file .. ":" .. (at.start and at.start.line or 1)
end

local function trimmed(text) return ((text or ""):gsub("^%s+", ""):gsub("%s+$", "")) end

-- Documentation text for reading: trimmed, with Doxygen's @ref markers dropped.
local function prose(text) return (trimmed(text):gsub("[@\\]ref%s+", "")) end

-- "(private) " for members that are not public.
local function accessPrefix(item)
    local access = item.access or ""
    return (access == "private" or access == "protected") and ("(" .. access .. ") ") or ""
end

-- Flat lists show short names, so they sort by short name, ignoring case, then by full name.
local function sortedByName(list)
    for _, entry in ipairs(list) do
        entry.sort_key = names.short(entry.name):lower()
    end
    table.sort(list, function(a, b)
        if a.sort_key ~= b.sort_key then return a.sort_key < b.sort_key end
        return a.name < b.name
    end)
    return list
end

-- Data -------------------------------------------------------------------------------------

-- Every documented entity becomes an entry: { kind, name, item }.
local namespaces, records, functions, concepts, everything = {}, {}, {}, {}, {}
local namespaceByName, recordByName = {}, {}
local membersByOwner, fieldsByOwner = {}, {}

local function remember(entry)
    everything[#everything + 1] = entry
    return entry
end

for _, item in ipairs(context.namespaces or {}) do
    local entry = remember({ kind = "namespace", name = item.name, item = item, children = {} })
    namespaces[#namespaces + 1] = entry
    namespaceByName[item.name] = entry
end
for _, category in ipairs({ { "classes", "class" }, { "structs", "struct" }, { "unions", "union" } }) do
    for _, item in ipairs(context[category[1]] or {}) do
        local entry = remember({ kind = category[2], name = item.name, item = item, children = {} })
        records[#records + 1] = entry
        if item.name ~= "" then recordByName[item.name] = entry end
    end
end
for _, item in ipairs(context.functions or {}) do
    functions[#functions + 1] = remember({ kind = "function", name = item.name, item = item })
end
for _, item in ipairs(context.concepts or {}) do
    concepts[#concepts + 1] = remember({ kind = "concept", name = item.name, item = item })
end
for _, item in ipairs(context.memberFunctions or {}) do
    local owner = item.className or ""
    membersByOwner[owner] = membersByOwner[owner] or {}
    table.insert(membersByOwner[owner], item)
    remember({ kind = "method", name = owner .. "::" .. item.name, item = item })
end
for _, item in ipairs(context.variables or {}) do
    if item.className and item.className ~= "" then
        fieldsByOwner[item.className] = fieldsByOwner[item.className] or {}
        table.insert(fieldsByOwner[item.className], item)
    end
    remember({ kind = "variable", name = item.name, item = item })
end
for _, category in ipairs({ { "enums", "enum" }, { "typeAliases", "alias" }, { "macros", "macro" } }) do
    for _, item in ipairs(context[category[1]] or {}) do
        remember({ kind = category[2], name = item.name, item = item })
    end
end
sortedByName(functions)
sortedByName(concepts)
for _, entry in ipairs(everything) do
    entry.search = entry.name:lower()
end
table.sort(everything, function(a, b) return a.name == b.name and a.kind < b.kind or a.name < b.name end)

-- The innermost known namespace that contains a name.
local function containingNamespace(name)
    local scope = names.scope(name)
    while scope and not namespaceByName[scope] do
        scope = names.scope(scope)
    end
    return scope and namespaceByName[scope]
end

-- What each namespace holds directly, for its details.
for _, entry in ipairs(everything) do
    if entry.kind ~= "method" and not (entry.kind == "variable" and (entry.item.className or "") ~= "") then
        local owner = containingNamespace(entry.name)
        if owner then
            owner.contents = owner.contents or {}
            owner.contents[entry.kind] = (owner.contents[entry.kind] or 0) + 1
        end
    end
end

-- Namespaces sort before other kinds, then everything by name.
local function sortTree(nodes)
    table.sort(nodes, function(a, b)
        if (a.kind == "namespace") ~= (b.kind == "namespace") then return a.kind == "namespace" end
        return a.name < b.name
    end)
    for _, node in ipairs(nodes) do
        sortTree(node.children)
    end
    return nodes
end

-- The namespace tree.
local namespaceRoots = {}
for _, entry in ipairs(namespaces) do
    local parent = containingNamespace(entry.name)
    table.insert(parent and parent.children or namespaceRoots, entry)
end
sortTree(namespaceRoots)

-- The class tree: records under their enclosing record, or under copies of the namespaces that hold them.
local classRoots, classNamespaces = {}, {}

local function classNamespace(entry)
    if not entry then return nil end
    if not classNamespaces[entry.name] then
        local node = { kind = "namespace", name = entry.name, item = entry.item, children = {} }
        classNamespaces[entry.name] = node
        local parent = classNamespace(containingNamespace(entry.name))
        table.insert(parent and parent.children or classRoots, node)
    end
    return classNamespaces[entry.name]
end

for _, entry in ipairs(records) do
    local enclosing = recordByName[entry.item.enclosingRecord or ""]
    local parent = enclosing or classNamespace(containingNamespace(entry.name))
    table.insert(parent and parent.children or classRoots, entry)
end
sortTree(classRoots)

-- Details --------------------------------------------------------------------------------

-- A heading and up to kMaxListed lines under it, or nothing for an empty list.
local function section(blocks, title, lines)
    if #lines == 0 then return end
    blocks[#blocks + 1] = tui.text("")
    blocks[#blocks + 1] = tui.text(title, { bold = true })
    for index = 1, math.min(#lines, kMaxListed) do
        blocks[#blocks + 1] = tui.paragraph("  " .. lines[index])
    end
    if #lines > kMaxListed then
        blocks[#blocks + 1] = tui.text(string.format("  … %d more", #lines - kMaxListed), { dim = true })
    end
end

local function described(doc, list) -- "name — description" lines for documented parameters
    local lines = {}
    for _, entry in ipairs(list or {}) do
        local text = prose(entry.description)
        lines[#lines + 1] = entry.name .. (text ~= "" and (" — " .. text) or "")
    end
    return lines
end

local function details(entry, skip)
    if not entry then return tui.text("Nothing selected", { dim = true }) end
    local item = entry.item
    local doc = item.hasDocumentation and item.documentation or {}
    local blocks = {
        tui.hbox({
            tui.text(entry.kind .. " ", { color = kKindColors[entry.kind] or "gray" }),
            tui.text(display(entry.name ~= "" and entry.name or "(anonymous)"), { bold = true }),
        }),
    }
    if entry.kind ~= "namespace" then
        local kind = entry.kind == "method" and "method" or entry.kind
        blocks[#blocks + 1] = tui.paragraph(display(signatures.signature(kind, item)), { color = "yellow" })
    end
    local at = where(item)
    if at then blocks[#blocks + 1] = tui.text(at, { dim = true }) end

    local brief, description = prose(doc.brief), prose(doc.description)
    if brief ~= "" or description ~= "" then blocks[#blocks + 1] = tui.separator() end
    if brief ~= "" then blocks[#blocks + 1] = tui.paragraph(brief) end
    if description ~= "" then
        blocks[#blocks + 1] = tui.text("")
        blocks[#blocks + 1] = tui.paragraph(description)
    end

    section(blocks, "Template parameters", described(doc, doc.templateParameters))
    section(blocks, "Parameters", described(doc, doc.parameters))
    local returns = {}
    for _, tag in ipairs(doc.tags or {}) do
        if tag.kind == "return" or tag.kind == "retval" then returns[#returns + 1] = prose(tag.description) end
    end
    section(blocks, "Returns", returns)

    if entry.kind == "class" or entry.kind == "struct" or entry.kind == "union" then
        local bases, members, fields = {}, {}, {}
        for _, base in ipairs(item.bases or {}) do
            bases[#bases + 1] = trimmed(
                (base.access or "") .. " " .. display(base.qualifiedName ~= "" and base.qualifiedName or base.type)
            )
        end
        for _, member in ipairs(membersByOwner[item.name] or {}) do
            members[#members + 1] = accessPrefix(member) .. display(signatures.callable(member, true))
        end
        for _, field in ipairs(fieldsByOwner[item.name] or {}) do
            fields[#fields + 1] = accessPrefix(field) .. display((field.type or "") .. " " .. names.short(field.name))
        end
        section(blocks, "Bases", bases)
        section(blocks, "Fields", fields)
        section(blocks, "Member functions", members)
    elseif entry.kind == "namespace" then
        local counts = {}
        for _, kind in ipairs({
            "namespace",
            "class",
            "struct",
            "union",
            "concept",
            "function",
            "enum",
            "alias",
            "variable",
        }) do
            local count = (entry.contents or {})[kind]
            if count then counts[#counts + 1] = string.format("%d %s", count, kind) end
        end
        section(blocks, "Contents", counts)
    end

    -- Scrolling drops whole blocks from the top; the header stays so the pane keeps its title.
    local shown = { blocks[1] }
    for index = 2 + (skip or 0), #blocks do
        shown[#shown + 1] = blocks[index]
    end
    return tui.vbox(shown)
end

-- Tabs -------------------------------------------------------------------------------------

-- Visible rows of a tree: { entry, depth, open }, skipping the children of folded nodes.
local function flatten(roots, folded)
    local rows = {}

    local function visit(node, depth)
        local open = not folded[node]
        rows[#rows + 1] = { entry = node, depth = depth, open = open }
        if open then
            for _, child in ipairs(node.children or {}) do
                visit(child, depth + 1)
            end
        end
    end

    for _, root in ipairs(roots) do
        visit(root, 0)
    end
    return rows
end

local function flat(entries)
    local rows = {}
    for index, entry in ipairs(entries) do
        rows[index] = { entry = entry, depth = 0 }
    end
    return rows
end

-- The rows a search shows: entries whose name contains every word of the query, ignoring case.
local function searchRows(query)
    local words = {}
    for word in query:lower():gmatch("%S+") do
        words[#words + 1] = word
    end
    local rows = {}
    for _, entry in ipairs(everything) do
        local all = #words > 0
        for _, word in ipairs(words) do
            if not entry.search:find(word, 1, true) then
                all = false
                break
            end
        end
        if all then rows[#rows + 1] = { entry = entry, depth = 0, qualified = true } end
    end
    return rows
end

local tabs = {
    { title = "Namespaces", tree = namespaceRoots },
    { title = "Classes", tree = classRoots },
    { title = "Functions", rows = flat(functions) },
    { title = "Concepts", rows = flat(concepts) },
    { title = "Search", search = true },
}
for _, tab in ipairs(tabs) do
    tab.selected, tab.folded = 1, {}
end

-- The rows of a tab in its current state.
local function rowsOf(model, tab)
    if tab.tree then return flatten(tab.tree, tab.folded) end
    if tab.search then
        if tab.query_rows ~= model.query then
            tab.cached, tab.query_rows = searchRows(model.query), model.query
        end
        return tab.cached
    end
    return tab.rows
end

-- View -------------------------------------------------------------------------------------

local function rowElement(row)
    local entry = row.entry
    local marker = "  "
    if entry.children and #entry.children > 0 then marker = row.open and "▾ " or "▸ " end
    local label = names.short(entry.name)
    if label == "" then label = "(anonymous)" end
    return tui.hbox({
        tui.text(string.rep("  ", row.depth) .. marker),
        tui.text(label, { color = kKindColors[entry.kind] }),
        row.qualified and tui.text(" " .. entry.kind, { dim = true }) or tui.text(""),
    })
end

-- A window of rows around the selection, and the selection's index inside it.
local function windowed(rows, selected, capacity)
    local first = math.max(1, math.min(selected - capacity // 2, #rows - capacity + 1))
    local last = math.min(#rows, first + capacity - 1)
    local shown = {}
    for index = first, last do
        shown[#shown + 1] = rowElement(rows[index])
    end
    return shown, selected - first + 1
end

local function tabBar(model)
    local items = {}
    for index, tab in ipairs(tabs) do
        local label = string.format(" %d %s ", index, tab.title)
        items[#items + 1] = index == model.tab and tui.text(label, { bold = true, inverted = true, color = "cyan" })
            or tui.text(label, { dim = true })
    end
    items[#items + 1] = tui.filler()
    items[#items + 1] = tui.text(string.format("%d files ", #files), { dim = true })
    return tui.hbox(items)
end

local function view(model)
    local tab = tabs[model.tab]
    local rows = rowsOf(model, tab)
    local height = model.snapshotHeight or tui.size().height
    local capacity = math.max(1, height - (tab.search and 8 or 6))
    local items, selected = windowed(rows, tab.selected, capacity)
    model.first, model.visible = tab.selected - selected + 1, #items
    local left = {}
    if tab.search then
        left[#left + 1] = tui.hbox({
            tui.text("/ ", { bold = true, color = "cyan" }),
            tui.input({ value = model.query, placeholder = "search every symbol" }),
        })
        left[#left + 1] = tui.separator()
    end
    left[#left + 1] = tui.list({ items = items, selected = selected, style = { flex = true } })
    local current = rows[tab.selected]
    local position = #rows > 0 and string.format("%d/%d", tab.selected, #rows) or "empty"

    return tui.window(
        " Project ",
        tui.vbox({
            tabBar(model),
            tui.separator(),
            tui.hbox({
                tui.vbox(left, { width = kListWidth }),
                tui.separator(),
                tui.vbox({ details(current and current.entry, model.scroll) }, { flex = true }),
            }, { flex = true }),
            tui.separator(),
            tui.hbox({
                tui.text(position, { dim = true }),
                tui.filler(),
                tui.text(
                    "tab/1-5 · / search · click select · ←→ fold · ^d/^u scroll · ⏎ open · q quit",
                    { dim = true }
                ),
            }),
        })
    )
end

-- Update -----------------------------------------------------------------------------------

local function selectRow(tab, rows, index) tab.selected = math.max(1, math.min(index, math.max(#rows, 1))) end

-- Fold or unfold the selected tree node, or move to its parent or first child.
local function fold(tab, rows, open)
    local row = rows[tab.selected]
    if not row or not tab.tree then return end
    local hasChildren = row.entry.children and #row.entry.children > 0
    if open then
        if hasChildren and not row.open then
            tab.folded[row.entry] = nil
        elseif hasChildren then
            selectRow(tab, rows, tab.selected + 1)
        end
    elseif hasChildren and row.open then
        tab.folded[row.entry] = true
    else
        for index = tab.selected - 1, 1, -1 do
            if rows[index].depth < row.depth then
                selectRow(tab, rows, index)
                break
            end
        end
    end
end

local function update(model, event)
    local key = event.key
    local tab = tabs[model.tab]
    local rows = rowsOf(model, tab)
    if key == "mouse" then
        if event.button == "wheel_up" or event.button == "wheel_down" then
            selectRow(tab, rows, tab.selected + (event.button == "wheel_up" and -3 or 3))
            model.scroll = 0
            return
        end
        if event.button ~= "left" or event.motion ~= "pressed" then return end
        if event.y == 1 then
            local x = 1
            for index, candidate in ipairs(tabs) do
                local width = #string.format(" %d %s ", index, candidate.title)
                if event.x >= x and event.x < x + width then
                    model.tab, model.scroll = index, 0
                    return
                end
                x = x + width
            end
        end
        if tab.search and event.y == 3 and event.x >= 3 and event.x <= kListWidth then return end
        local top = tab.search and 5 or 3
        if event.x >= 1 and event.x <= kListWidth and event.y >= top and event.y < top + (model.visible or 0) then
            local index = (model.first or 1) + event.y - top
            if index == tab.selected then
                local row = rows[index]
                if row and where(row.entry.item) then return tui.quit(row.entry) end
            else
                selectRow(tab, rows, index)
            end
            model.scroll = 0
        end
        return
    end
    if key == "ctrl+d" or key == "ctrl+u" then
        model.scroll = math.max(0, model.scroll + (key == "ctrl+d" and 3 or -3))
        return
    end
    -- Any other key may change the selection, so the details start from the top again.
    model.scroll = 0

    if key == "tab" or key == "shift+tab" then
        model.tab = (model.tab + (key == "tab" and 0 or -2)) % #tabs + 1
        return
    end
    if tab.search then
        if key == "escape" then
            if model.query == "" then return tui.quit(nil) end
            model.query, tab.selected = "", 1
            return
        end
        if key == "backspace" then
            model.query, tab.selected = model.query:sub(1, -2), 1
            return
        end
        if event.character then
            model.query, tab.selected = model.query .. event.character, 1
            return
        end
    else
        if key == "q" or key == "escape" then return tui.quit(nil) end
        if key == "/" then
            model.tab = #tabs
            return
        end
        local number = tonumber(key)
        if number and tabs[number] then
            model.tab = number
            return
        end
    end

    if key == "enter" then
        local row = rows[tab.selected]
        if row and where(row.entry.item) then return tui.quit(row.entry) end
    elseif key == "up" then
        selectRow(tab, rows, tab.selected - 1)
    elseif key == "down" then
        selectRow(tab, rows, tab.selected + 1)
    elseif key == "pageup" then
        selectRow(tab, rows, tab.selected - 20)
    elseif key == "pagedown" then
        selectRow(tab, rows, tab.selected + 20)
    elseif key == "home" then
        selectRow(tab, rows, 1)
    elseif key == "end" then
        selectRow(tab, rows, #rows)
    elseif key == "left" or key == "right" then
        fold(tab, rows, key == "right")
    end
end

-- Run --------------------------------------------------------------------------------------

local model = { tab = 1, query = "", scroll = 0 }

if args.snapshot then
    local width, height = args.snapshot:match("^(%d+)x(%d+)$")
    if not width then vibe.log.fatal("snapshot must look like 120x40") end
    model.snapshotHeight = tonumber(height)
    for index, tab in ipairs(tabs) do
        if tab.title:lower() == (args.tab or ""):lower() then model.tab = index end
    end
    if args.query then model.query = args.query end
    io.write(tui.render(view(model), tonumber(width), tonumber(height)), "\n")
    return true
end

if not vibe.tui.isInteractive() then
    -- Without a terminal, print the namespace outline with what each namespace holds.
    for _, row in ipairs(flatten(namespaceRoots, {})) do
        local counts = {}
        for _, kind in ipairs({ "class", "struct", "function", "concept" }) do
            local count = (row.entry.contents or {})[kind]
            if count then counts[#counts + 1] = string.format("%d %s", count, kind) end
        end
        io.write(
            string.rep("  ", row.depth),
            display(row.entry.name),
            #counts > 0 and ("  (" .. table.concat(counts, ", ") .. ")") or "",
            "\n"
        )
    end
    return true
end

local editor = os.getenv("VISUAL") or os.getenv("EDITOR") or "vi"
while true do
    local chosen = tui.run({ model = model, view = view, update = update })
    if not chosen then break end
    local at = location(chosen.item)
    local quoted = "'" .. at.file:gsub("'", "'\\''") .. "'"
    os.execute(string.format("%s +%d %s", editor, at.start and at.start.line or 1, quoted))
end
return true
