-- List direct callers and derived records for selected symbols.
-- Usage: vibe cast change-impact paths=src symbols=::project::Widget,::project::run
assert(vibe, "Vibe Lua API is unavailable")
local args = vibe.args or {}
if not args.symbols or args.symbols == "" then vibe.fatal("pass symbols=NAME[,NAME...]") end
local util = dofile(vibe.spellDir .. "/lib/codebase.lua")
local files = util.files(args.paths or "src")
local projectResult = vibe.project(files, { documentation = false, trees = files })
if projectResult:has_error() then vibe.fatal(projectResult:error()) end
local project = projectResult:value()
local context = project:context({
    categories = { "classes", "structs", "unions" },
    fields = {
        classes = { "name", "bases", "locations" },
        structs = { "name", "bases", "locations" },
        unions = { "name", "bases", "locations" },
    },
})

local wanted = {}
local start, parens, angles = 1, 0, 0
for index = 1, #args.symbols + 1 do
    local char = args.symbols:sub(index, index)
    if char == "(" then
        parens = parens + 1
    elseif char == ")" then
        parens = math.max(0, parens - 1)
    elseif char == "<" and args.symbols:sub(1, index - 1):match("operator<*$") == nil then
        angles = angles + 1
    elseif char == ">" then
        angles = math.max(0, angles - 1)
    elseif (char == "," and parens == 0 and angles == 0) or char == "" then
        local name = args.symbols:sub(start, index - 1):match("^%s*(.-)%s*$")
        if name ~= "" then wanted[name] = true end
        start = index + 1
    end
end

local hits = {}
for _, file in ipairs(files) do
    for _, match in ipairs(project:query(file, "(call_expression) @call")) do
        local targets = project:callTargets(match.call)
        if not targets.ambiguous and #targets.candidates == 1 then
            local candidate = targets.candidates[1]
            local target = candidate.qualifiedName
            if wanted[candidate.identityKey] or wanted[target] then
                local point = match.call:startPoint()
                hits[file .. ":" .. (point.row + 1) .. ": calls " .. target] = true
            end
        end
    end
end

for _, category in ipairs({ "classes", "structs", "unions" }) do
    for _, record in ipairs(context[category] or {}) do
        for _, base in ipairs(record.bases or {}) do
            if wanted[base.qualifiedName] or wanted[base.type] then
                local baseName = base.qualifiedName or base.type
                hits[util.location(record) .. ": " .. record.name .. " derives from " .. baseName] = true
            end
        end
    end
end

local sorted = {}
for hit in pairs(hits) do
    sorted[#sorted + 1] = hit
end
table.sort(sorted)
for _, hit in ipairs(sorted) do
    vibe.message("info", hit)
end
vibe.message("info", string.format("Found %d direct impacts", #sorted))
return true
