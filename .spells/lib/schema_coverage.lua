-- Data members of a model that its serializers never read, so spells and templates cannot see them.
-- The model is every record reachable from a root type through data member types. A member counts as exposed
-- when an exposing file reads it through `.` or `->`. Members and records documented with @internal are exempt.
local M = {}

M.rule = "schema-coverage"

local kFieldRead = "(field_expression argument: (_) @object field: (field_identifier) @field)"

local function short(name) return name:match("([%w_]+)$") end

local function outer(scope) return scope:match("^(.*)::[%w_]+$") or "" end

-- The record a written name refers to from inside owner, searched from the innermost scope outwards.
local function lookup(project, owner, name)
    if name:sub(1, 2) == "::" then return project:record(name) and name or nil end
    local scope = owner
    while true do
        local candidate = scope .. "::" .. name
        if project:record(candidate) then return candidate end
        if scope == "" then return nil end
        scope = outer(scope)
    end
end

-- The records a member type spelling names, including template arguments such as std::vector<Item>.
local function referenced(project, owner, spelling)
    local found = {}
    local function visit(spelled)
        local record = lookup(project, owner, spelled.name)
        if record then found[#found + 1] = record end
        for _, argument in ipairs(spelled.args) do
            if type(argument) ~= "string" then visit(argument) end
        end
    end
    local parsed = vibe.cpp.parseType(spelling)
    if parsed then visit(parsed) end
    return found
end

-- Every documentation table carries isInternal; without it this vibe predates @internal and would report
-- every exempt member.
local function internal(entity)
    local documentation = entity.documentation
    if documentation == nil then return false end
    assert(documentation.isInternal ~= nil, "schema-coverage needs a vibe that reports documentation.isInternal")
    return documentation.isInternal
end

-- Which members the exposing files read: resolved reads by record, and the field names of reads whose
-- receiver type is unknown, which count for every record with such a member.
local function reads(project, files)
    local resolved, byName = {}, {}
    for _, file in ipairs(files) do
        local source = project:source(file)
        for _, match in ipairs(project:query(file, kFieldRead)) do
            local field = match.field:text(source)
            local receiver = project:typeOf(match.object)
            if receiver then
                resolved[receiver.name .. "::" .. field] = true
            else
                byName[field] = true
            end
        end
    end
    return resolved, byName
end

-- Return { file, line, rule, message } for each unexposed member of the model rooted at options.root, read
-- by options.files (paths as the project knows them).
function M.check(project, options)
    local context = project:context({
        categories = { "structs", "classes", "variables" },
        fields = {
            structs = { "name", "documentation" },
            classes = { "name", "documentation" },
            variables = { "name", "className", "type", "isStatic", "locations", "documentation" },
        },
    })
    local internalRecords = {}
    for _, kind in ipairs({ "structs", "classes" }) do
        for _, record in ipairs(context[kind]) do
            if internal(record) then internalRecords[record.name] = true end
        end
    end
    local members = {}
    for _, variable in ipairs(context.variables) do
        if variable.className ~= "" and not variable.isStatic then
            members[variable.className] = members[variable.className] or {}
            table.insert(members[variable.className], variable)
        end
    end

    local model, order = {}, {}
    local function visit(record)
        if model[record] or internalRecords[record] then return end
        model[record] = true
        order[#order + 1] = record
        for _, member in ipairs(members[record] or {}) do
            if not internal(member) then
                for _, child in ipairs(referenced(project, record, member.type)) do
                    visit(child)
                end
            end
        end
    end
    local root = lookup(project, "", options.root)
    if not root then return nil, "schema root " .. options.root .. " is not a scanned record" end
    visit(root)

    local resolved, byName = reads(project, options.files)
    local exposedBy = {}
    for _, file in ipairs(options.files) do
        exposedBy[#exposedBy + 1] = file:match("[^/]+$")
    end
    local findings = {}
    for _, record in ipairs(order) do
        for _, member in ipairs(members[record] or {}) do
            local name = short(member.name)
            if not internal(member) and not resolved[record .. "::" .. name] and not byName[name] then
                local at = member.locations[1]
                findings[#findings + 1] = {
                    file = at.file,
                    line = at.start.line,
                    rule = M.rule,
                    message = ("%s::%s is never read by %s; expose it or document it @internal"):format(
                        short(record),
                        name,
                        table.concat(exposedBy, ", ")
                    ),
                }
            end
        end
    end
    table.sort(findings, function(a, b)
        if a.file ~= b.file then return a.file < b.file end
        return a.line < b.line
    end)
    return findings
end

return M
