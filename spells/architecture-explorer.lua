-- Explore module dependencies and the includes that explain them.
-- Usage: vibe cast architecture-explorer paths=src [rules=.spells/architecture-rules.lua] [view=modules|files|types|calls] [from=NAME to=NAME] [snapshot=120x40]
-- Select a source with Enter, then a destination. / filters modules, Esc clears the source, q quits.
assert(vibe, "Vibe Lua API is unavailable")
local args = vibe.args or {}
local tui = vibe.tui
local files = dofile(vibe.spellDir .. "/lib/codebase.lua").files(args.paths or "src")
local rules = args.rules and dofile(args.rules) or {}

local function normalize(path)
    local parts = {}
    for part in path:gmatch("[^/]+") do
        if part == ".." then
            table.remove(parts)
        elseif part ~= "." then
            parts[#parts + 1] = part
        end
    end
    return (path:sub(1, 1) == "/" and "/" or "") .. table.concat(parts, "/")
end

local roots = {}
for path in (args.paths or "src"):gmatch("[^:]+") do
    roots[#roots + 1] = normalize(path)
end
local function module(file)
    for _, mapping in ipairs(rules.modules or {}) do
        if file:sub(1, #mapping[1]) == mapping[1] or file:find("/" .. mapping[1], 1, true) then return mapping[2] end
    end
    if rules.strict_modules then return nil end
    for _, root in ipairs(roots) do
        local relative
        if file:sub(1, #root + 1) == root .. "/" then relative = file:sub(#root + 2) end
        if not relative then
            local at = file:find("/" .. root .. "/", 1, true)
            if at then relative = file:sub(at + #root + 2) end
        end
        if relative then return relative:match("^([^/]+)/") or "_root" end
    end
end

vibe.log.status("Architecture explorer", string.format("Scanning %d files", #files))
local project = vibe.project(files, { documentation = false }):value()
local edges, modules = {}, {}
local fileEdges, fileNodes = {}, {}
local function addEdge(graph, source, target, reason)
    if not source or not target or source == target then return end
    graph[source] = graph[source] or {}
    graph[source][target] = graph[source][target] or {}
    graph[source][target][#graph[source][target] + 1] = reason
end
for _, scanned in ipairs(project:context({ categories = { "files" } }).files) do
    local source = module(scanned.name)
    fileNodes[scanned.name] = true
    if source then modules[source] = true end
    for _, include in ipairs(scanned.includes or {}) do
        local target = include.resolved and module(include.resolved)
        if source and target and source ~= target then
            modules[target] = true
            addEdge(edges, source, target, {
                file = scanned.name,
                line = include.location.start.line,
                description = "includes " .. include.path .. " -> " .. include.resolved,
            })
        end
        if include.resolved and fileNodes[include.resolved] ~= false then
            addEdge(fileEdges, scanned.name, include.resolved, {
                file = scanned.name,
                line = include.location.start.line,
                description = "includes " .. include.path,
            })
        end
    end
end
local function sortedNames(nodes)
    local result = {}
    for name in pairs(nodes) do
        result[#result + 1] = name
    end
    table.sort(result)
    return result
end
local function sortReasons(graph)
    for _, destinations in pairs(graph) do
        for _, reasons in pairs(destinations) do
            table.sort(reasons, function(a, b) return a.file == b.file and a.line < b.line or a.file < b.file end)
        end
    end
end
sortReasons(edges)
sortReasons(fileEdges)

-- Build a type dependency graph from inheritance, fields, and member signatures.
local context =
    project:context({ categories = { "classes", "structs", "unions", "variables", "memberFunctions", "functions" } })
local records, typeEdges = {}, {}
for _, category in ipairs({ "classes", "structs", "unions" }) do
    for _, record in ipairs(context[category] or {}) do
        records[record.name] = record
    end
end
local function typeTarget(token, owner)
    if records[token] then return token end
    if records["::" .. token] then return "::" .. token end
    local scope = owner
    while scope do
        scope = scope:match("^(.*)::[^:]+$")
        if scope and records[scope .. "::" .. token] then return scope .. "::" .. token end
    end
    local resolved = project:resolveType(token)
    return resolved and records[resolved.name] and resolved.name or nil
end
local function addTypeUsage(owner, written, description, at)
    if not records[owner] then return end
    for token in (written or ""):gmatch("[%a_][%w_:]*") do
        local target = typeTarget(token, owner)
        if target then
            addEdge(typeEdges, owner, target, {
                file = at and at.file or "",
                line = at and at.start and at.start.line or 1,
                description = description,
            })
        end
    end
end
for name, record in pairs(records) do
    for _, base in ipairs(record.bases or {}) do
        local baseName = base.qualifiedName ~= "" and base.qualifiedName or base.type
        addTypeUsage(name, baseName, "derives from " .. baseName, base.location)
    end
end
for _, field in ipairs(context.variables or {}) do
    addTypeUsage(field.className, field.type, "field " .. field.name .. ": " .. (field.type or ""), field.location)
end
for _, member in ipairs(context.memberFunctions or {}) do
    local at = member.locations and member.locations[1] or member.location
    addTypeUsage(member.className, member.returnType, "return type of " .. member.name, at)
    for _, parameter in ipairs(member.parameters or {}) do
        addTypeUsage(member.className, parameter.type, "parameter of " .. member.name, at)
    end
    for _, call in ipairs(member.calls or {}) do
        addTypeUsage(member.className, call.name, member.name .. " calls " .. call.name, at)
    end
end
sortReasons(typeEdges)

-- Resolved calls connect source files; each edge names the callee and call site.
local callableFiles, callEdges = {}, {}
for _, category in ipairs({ "functions", "memberFunctions" }) do
    for _, callable in ipairs(context[category] or {}) do
        local at = callable.locations and callable.locations[1] or callable.location
        if callable.identityKey and at then callableFiles[callable.identityKey] = at.file end
    end
end
for _, file in ipairs(files) do
    for _, match in ipairs(project:query(file, "(call_expression) @call")) do
        local targets = project:callTargets(match.call)
        if not targets.ambiguous and #targets.candidates == 1 then
            local candidate = targets.candidates[1]
            local targetFile = callableFiles[candidate.identityKey]
            if targetFile then
                addEdge(callEdges, file, targetFile, {
                    file = file,
                    line = match.call:startPoint().row + 1,
                    description = "calls " .. (candidate.qualifiedName or candidate.identityKey),
                })
            end
        end
    end
end
sortReasons(callEdges)

local graphs = {
    { title = "Modules", nodes = modules, edges = edges },
    { title = "Files", nodes = fileNodes, edges = fileEdges },
    { title = "Types", nodes = records, edges = typeEdges },
    { title = "Calls", nodes = fileNodes, edges = callEdges },
}
local active = 1
local names = sortedNames(modules)
local cwd = (os.getenv("PWD") or "") .. "/"
local function display(name)
    if name:sub(1, #cwd) == cwd then return name:sub(#cwd + 1) end
    return name
end
local function activate(index)
    active = index
    edges = graphs[index].edges
    names = sortedNames(graphs[index].nodes)
end
if args.view then
    local found
    for index, graph in ipairs(graphs) do
        if graph.title:lower() == args.view:lower() then found = index end
    end
    assert(found, "view must be modules, files, types, or calls")
    activate(found)
end

local function neighbors(node)
    local result = {}
    for name in pairs(edges[node] or {}) do
        result[#result + 1] = name
    end
    table.sort(result)
    return result
end

-- Breadth first search gives the shortest module chain. Each hop retains its source include.
local function path(from, to)
    if not from or not to then return nil end
    if from == to then return { from } end
    local queue, previous = { from }, { [from] = false }
    local head = 1
    while queue[head] do
        local current = queue[head]
        head = head + 1
        for _, nextName in ipairs(neighbors(current)) do
            if previous[nextName] == nil then
                previous[nextName] = current
                if nextName == to then
                    local chain = { to }
                    while chain[1] ~= from do
                        table.insert(chain, 1, previous[chain[1]])
                    end
                    return chain
                end
                queue[#queue + 1] = nextName
            end
        end
    end
end

local function explanation(from, to)
    local chain = path(from, to)
    if not chain then
        return { display(from) .. " has no resolved " .. graphs[active].title:lower() .. " path to " .. display(to) }
    end
    local shownChain = {}
    for _, node in ipairs(chain) do
        shownChain[#shownChain + 1] = display(node)
    end
    local lines = { table.concat(shownChain, " -> ") }
    for index = 1, #chain - 1 do
        local a, b = chain[index], chain[index + 1]
        local reasons = edges[a][b]
        lines[#lines + 1] =
            string.format("%s -> %s (%d site%s)", display(a), display(b), #reasons, #reasons == 1 and "" or "s")
        for i = 1, math.min(#reasons, 30) do
            local reason = reasons[i]
            lines[#lines + 1] = string.format("  %s:%d  %s", display(reason.file), reason.line, reason.description)
        end
        if #reasons > 30 then lines[#lines + 1] = string.format("  ... %d more", #reasons - 30) end
    end
    return lines
end

local function printLines(lines)
    for _, line in ipairs(lines) do
        io.write(line, "\n")
    end
end
if args.from or args.to then
    assert(args.from and args.to, "from= and to= must be given together")
    assert(graphs[active].nodes[args.from], "Unknown source: " .. args.from)
    assert(graphs[active].nodes[args.to], "Unknown destination: " .. args.to)
    printLines(explanation(args.from, args.to))
    return true
end

local model = { selected = 1, query = "", searching = false, source = nil, target = nil, scroll = 0 }
local function matches(state)
    local result = {}
    for _, name in ipairs(names) do
        if name:lower():find(state.query:lower(), 1, true) then result[#result + 1] = name end
    end
    return result
end
local function detail(state, current)
    local lines = {}
    if state.source and state.target then return explanation(state.source, state.target) end
    if state.source then
        lines[#lines + 1] = "Source: " .. display(state.source)
        lines[#lines + 1] = "Select a destination and press Enter."
    elseif current then
        lines[#lines + 1] = graphs[active].title .. ": " .. display(current)
        lines[#lines + 1] = "Press Enter to choose this as the source."
    end
    local node = state.source or current
    if not node then return lines end
    lines[#lines + 1] = ""
    lines[#lines + 1] = "Direct dependencies:"
    for _, nextName in ipairs(neighbors(node)) do
        lines[#lines + 1] = string.format("  %s (%d sites)", display(nextName), #edges[node][nextName])
    end
    lines[#lines + 1] = ""
    lines[#lines + 1] = "Used by:"
    for _, name in ipairs(names) do
        if edges[name] and edges[name][node] then
            lines[#lines + 1] = string.format("  %s (%d sites)", display(name), #edges[name][node])
        end
    end
    return lines
end
local function view(state)
    local shown = matches(state)
    local selected = math.max(1, math.min(state.selected, #shown))
    local height = state.snapshotHeight or tui.size().height
    local capacity = math.max(1, height - 7)
    local first = math.max(1, math.min(selected - capacity // 2, #shown - capacity + 1))
    local rows = {}
    for i = first, math.min(#shown, first + capacity - 1) do
        rows[#rows + 1] = tui.text(display(shown[i]) .. (shown[i] == state.source and "  [source]" or ""))
    end
    state.first, state.visible = first, #rows
    local lines = detail(state, shown[selected])
    local blocks = {}
    for i = 1 + state.scroll, math.min(#lines, 100 + state.scroll) do
        blocks[#blocks + 1] = tui.paragraph(lines[i])
    end
    return tui.window(
        " Architecture ",
        tui.vbox({
            tui.hbox({
                tui.text(" 1 Modules ", { inverted = active == 1 }),
                tui.text(" 2 Files ", { inverted = active == 2 }),
                tui.text(" 3 Types ", { inverted = active == 3 }),
                tui.text(" 4 Calls ", { inverted = active == 4 }),
            }),
            tui.hbox({
                tui.text("/ ", { color = "cyan" }),
                tui.input({ value = state.query, placeholder = "filter " .. graphs[active].title:lower() }),
            }),
            tui.separator(),
            tui.hbox({
                tui.vbox(
                    { tui.list({ items = rows, selected = selected - first + 1, style = { flex = true } }) },
                    { width = 34 }
                ),
                tui.separator(),
                tui.vbox(blocks, { flex = true }),
            }, { flex = true }),
            tui.separator(),
            tui.text(
                "1-4 view · / search · click select · Enter choose · Esc clear · ^d/^u scroll · q quit",
                { dim = true }
            ),
        })
    )
end
local function update(state, event)
    local key = event.key
    if key == "mouse" then
        if event.button == "wheel_up" or event.button == "wheel_down" then
            state.selected =
                math.max(1, math.min(#matches(state), state.selected + (event.button == "wheel_up" and -3 or 3)))
            state.scroll = 0
            return
        end
        if event.button ~= "left" or event.motion ~= "pressed" then return end
        if event.y == 2 and event.x >= 3 and event.x < tui.size().width - 1 then
            state.searching = true
            return
        end
        if event.y == 1 then
            local positions = { { 1, 11 }, { 12, 20 }, { 21, 29 }, { 30, 38 } }
            for index, range in ipairs(positions) do
                if event.x >= range[1] and event.x <= range[2] then
                    activate(index)
                    state.selected, state.query, state.source, state.target, state.scroll = 1, "", nil, nil, 0
                    return
                end
            end
        end
        if event.x >= 1 and event.x <= 34 and event.y >= 4 and event.y < 4 + (state.visible or 0) then
            local index = (state.first or 1) + event.y - 4
            if index == state.selected then
                local current = matches(state)[index]
                if current then
                    if state.source and not state.target then
                        state.target = current
                    else
                        state.source, state.target = current, nil
                    end
                end
            else
                state.selected = index
            end
            state.scroll = 0
        end
        return
    end
    if key == "q" and not state.searching then return tui.quit(nil) end
    if key == "ctrl+d" or key == "ctrl+u" then
        state.scroll = math.max(0, state.scroll + (key == "ctrl+d" and 3 or -3))
        return
    end
    if key == "escape" then
        if state.searching then
            state.searching, state.query, state.selected = false, "", 1
        else
            state.source, state.target = nil, nil
        end
        return
    end
    if key == "/" then
        state.searching = true
        return
    end
    local tab = tonumber(key)
    if tab and graphs[tab] and not state.searching then
        activate(tab)
        state.selected, state.query, state.source, state.target, state.scroll = 1, "", nil, nil, 0
        return
    end
    if key == "backspace" and state.searching then
        state.query, state.selected = state.query:sub(1, -2), 1
    elseif event.character and state.searching then
        state.query, state.selected = state.query .. event.character, 1
    elseif key == "enter" then
        local current = matches(state)[state.selected]
        if current then
            if state.source and not state.target then
                state.target = current
            else
                state.source, state.target = current, nil
            end
            state.searching = false
        end
    elseif key == "up" then
        state.selected = math.max(1, state.selected - 1)
    elseif key == "down" then
        state.selected = math.min(#matches(state), state.selected + 1)
    elseif key == "pageup" then
        state.selected = math.max(1, state.selected - 20)
    elseif key == "pagedown" then
        state.selected = math.min(#matches(state), state.selected + 20)
    end
    state.scroll = 0
end
if args.snapshot then
    local width, height = args.snapshot:match("^(%d+)x(%d+)$")
    assert(width, "snapshot must look like 120x40")
    model.snapshotHeight = tonumber(height)
    io.write(tui.render(view(model), tonumber(width), tonumber(height)), "\n")
elseif vibe.tui.isInteractive() then
    tui.run({ model = model, view = view, update = update })
else
    printLines({ graphs[active].title .. " (use from=NAME to=NAME to explain a dependency):" })
    for _, name in ipairs(names) do
        printLines({ "  " .. display(name) })
    end
end
return true
