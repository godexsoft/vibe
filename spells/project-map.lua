-- Map namespaces and records, then render the DOT file with Graphviz when available.
-- Usage: vibe cast project-map [paths=src] [output=output/project-map]
-- paths= selects colon-separated source directories.
-- output= selects the output basename (default: output/project-map).
assert(vibe, "Vibe Lua API is unavailable")

local args = vibe.args or {}
local inputs = args.paths or "src"
local output = args.output or "output/project-map"
local directories = {}
for directory in inputs:gmatch("[^:]+") do
    directories[#directories + 1] = directory
end
assert(#directories > 0, "paths must contain a directory")
assert(output ~= "", "output must not be empty")

-- Quote a value as a DOT string literal.
local function dotString(value)
    return "\"" .. tostring(value):gsub("\\", "\\\\"):gsub("\"", "\\\""):gsub("\r", " "):gsub("\n", "\\n") .. "\""
end

-- Quote a value for the POSIX shell.
local function shellString(value) return "'" .. value:gsub("'", "'\\''") .. "'" end

local function short(name) return name:match("([^:]+)$") or name end

local function parentName(name) return name:match("^(.*)::[^:]+$") end

local files = vibe.findFiles(directories, { ".*\\.(h|hh|hpp|hxx|ipp|cpp|cc|cxx)$" }):value()
assert(#files > 0, "No C++ files found in paths")
vibe.status("Project map", string.format("Parsing %d files", #files))
local context = vibe.processSources(files):value()

local nodes, edges = {}, {}

-- Nodes are stored by id and emitted in sorted order at the end.
local function addNode(id, label, shape, color)
    if nodes[id] then return end
    nodes[id] = string.format(
        "  %s [label=%s, shape=%s, fillcolor=%s];",
        dotString(id),
        dotString(label),
        shape,
        dotString(color)
    )
end

local function addEdge(parent, child)
    edges[#edges + 1] = string.format("  %s -> %s;", dotString(parent), dotString(child))
end

-- Namespaces hang off their nearest parsed parent namespace, or the root.
addNode("root", "Project", "oval", "#dbeafe")
local namespaces = {}
for _, namespace in ipairs(context.namespaces or {}) do
    if namespace.name and namespace.name ~= "" then namespaces[namespace.name] = true end
end
local namespaceNames = {}
for name in pairs(namespaces) do
    namespaceNames[#namespaceNames + 1] = name
end
table.sort(namespaceNames)
for _, name in ipairs(namespaceNames) do
    addNode("namespace:" .. name, short(name), "folder", "#e0f2fe")
    local parent = parentName(name)
    while parent and not namespaces[parent] do
        parent = parentName(parent)
    end
    addEdge(parent and "namespace:" .. parent or "root", "namespace:" .. name)
end

-- Records hang off their enclosing record, or else their nearest namespace.
local records = {}
for _, category in ipairs({
    { "classes", "class", "#dcfce7" },
    { "structs", "struct", "#fef3c7" },
    { "unions", "union", "#fce7f3" },
}) do
    for _, record in ipairs(context[category[1]] or {}) do
        if record.name and record.name ~= "" then
            records[record.name] = { kind = category[2], color = category[3], enclosing = record.enclosingRecord }
        end
    end
end
local recordNames = {}
for name in pairs(records) do
    recordNames[#recordNames + 1] = name
end
table.sort(recordNames)
for _, name in ipairs(recordNames) do
    local record = records[name]
    addNode("record:" .. name, short(name) .. "\n" .. record.kind, "box", record.color)
    local parent = record.enclosing
    if not parent or not records[parent] then
        parent = parentName(name)
        while parent and not namespaces[parent] do
            parent = parentName(parent)
        end
        parent = parent and "namespace:" .. parent or "root"
    else
        parent = "record:" .. parent
    end
    addEdge(parent, "record:" .. name)
end

local lines = {
    "digraph ProjectMap {",
    "  graph [rankdir=LR, overlap=false, splines=true];",
    "  node [style=filled, fontname=Helvetica];",
    "  edge [color=\"#94a3b8\"];",
}
for _, name in ipairs(namespaceNames) do
    lines[#lines + 1] = nodes["namespace:" .. name]
end
for _, name in ipairs(recordNames) do
    lines[#lines + 1] = nodes["record:" .. name]
end
lines[#lines + 1] = nodes.root
table.sort(edges)
for _, edge in ipairs(edges) do
    lines[#lines + 1] = edge
end
lines[#lines + 1] = "}"

-- Write the DOT file, then render the SVG when Graphviz is installed.
local dotFile, svgFile = output .. ".dot", output .. ".svg"
local written = vibe.writeFile(dotFile, table.concat(lines, "\n") .. "\n")
if written:has_error() then error(written:error()) end
local command = "dot -Tsvg " .. shellString(dotFile) .. " -o " .. shellString(svgFile)
local ok = os.execute(command .. " 2>/dev/null")
if ok then
    vibe.message(
        "info",
        string.format(
            "Mapped %d namespaces and %d records to %s and %s",
            #namespaceNames,
            #recordNames,
            dotFile,
            svgFile
        )
    )
else
    vibe.message("warn", string.format("Wrote %s; install Graphviz and run: %s", dotFile, command))
end
return true
