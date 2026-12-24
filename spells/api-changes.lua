-- Snapshot or compare the public declaration inventory against a saved baseline.
-- Usage: vibe cast api-changes paths=include snapshot=api.txt
--        vibe cast api-changes paths=include baseline=api.txt
assert(vibe, "Vibe Lua API is unavailable")
local args = vibe.args or {}
if not (args.snapshot or args.baseline) then vibe.fatal("pass snapshot=PATH or baseline=PATH") end

-- Headers under public_paths (default: paths) define the public API.
local util = dofile(vibe.spellDir .. "/lib/codebase.lua")
local _, context = util.context(args.paths or "src")
local publicFiles = {}
local publicSources = util.files(args.public_paths or args.paths or "src")
for _, file in ipairs(publicSources) do
    if file:match("%.h$") or file:match("%.hpp$") or file:match("%.ipp$") then publicFiles[file] = true end
end

-- True when any declaration or definition of item is in a public header.
local function publicLocation(item)
    for _, location in ipairs(item.locations or (item.location and { item.location }) or {}) do
        if publicFiles[location.file] then return true end
    end
    return false
end

local rows = {}
local categories =
    { "classes", "structs", "unions", "enums", "concepts", "typeAliases", "variables", "functions", "memberFunctions" }

-- Collapse whitespace so formatting changes do not count as API changes.
local function clean(s) return tostring(s or ""):gsub("%s+", " "):gsub("^ ", ""):gsub(" $", "") end

-- One tab-separated row per public declaration: category, name, return type, parameter types, const.
for _, category in ipairs(categories) do
    for _, item in ipairs(context[category] or {}) do
        if publicLocation(item) and item.access ~= "private" and item.access ~= "protected" then
            local name = util.name(item, category)
            if name ~= "" and not name:find("::detail::", 1, true) then
                local params = {}
                for _, p in ipairs(item.parameters or {}) do
                    params[#params + 1] = clean(p.type)
                end
                local signature = category
                    .. "\t"
                    .. clean(name)
                    .. "\t"
                    .. clean(item.returnType)
                    .. "\t"
                    .. table.concat(params, ",")
                    .. "\t"
                    .. clean(item.isConst and "const" or "")
                rows[signature] = true
            end
        end
    end
end

-- Write a new baseline, or compare against an existing one.
local sorted = {}
for row in pairs(rows) do
    sorted[#sorted + 1] = row
end
table.sort(sorted)
if args.snapshot then
    local written = vibe.writeFile(args.snapshot, table.concat(sorted, "\n") .. "\n")
    if written:has_error() then vibe.fatal(written:error()) end
    vibe.message("info", string.format("Saved %d declarations to %s", #sorted, args.snapshot))
    return true
end

local old = {}
local baseline = vibe.readFile(args.baseline)
if baseline:has_error() then vibe.fatal(baseline:error()) end
for row in baseline:value():gmatch("[^\r\n]+") do
    old[row] = true
end

-- Removals fail the check; additions are only reported.
local removed, added = 0, 0
for row in pairs(old) do
    if not rows[row] then
        removed = removed + 1
        vibe.message("warn", "Removed or changed: " .. row)
    end
end
for row in pairs(rows) do
    if not old[row] then
        added = added + 1
        vibe.message("info", "Added or changed: " .. row)
    end
end
vibe.message("info", string.format("API changes: %d removed/changed, %d added/changed", removed, added))
return removed == 0
