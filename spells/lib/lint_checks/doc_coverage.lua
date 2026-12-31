-- doc-coverage: public API declarations need complete documentation.
local M = { name = "doc-coverage", documentation = true, groupDocs = true }

function M.run(env)
    local args = env.args
    local files = env.targets
    local context = env.project:context()
    local publicInputs = args.public_paths or (args.paths or "src"):match("^[^:]+")
    -- A missing public directory only means it has no headers, so diff-review can lint any repository.
    local publicFiles = {}
    for directory in publicInputs:gmatch("[^:]+") do
        local found = vibe.findFiles({ directory }, { ".*\\.(h|hh|hpp|hxx|ipp)$" })
        if not found:has_error() then
            for _, file in ipairs(found:value()) do
                publicFiles[vibe.absolutePath(file)] = true
            end
        end
    end
    -- The scan may spell a file differently, for example relative to the current directory.
    local isPublic = {}
    local function public(file)
        if isPublic[file] == nil then isPublic[file] = publicFiles[vibe.absolutePath(file)] == true end
        return isPublic[file]
    end
    local function header(path)
        if type(path) ~= "string" then return false end
        local extension = path:match("%.([^.]+)$")
        return extension == "h" or extension == "hh" or extension == "hpp" or extension == "hxx" or extension == "ipp"
    end

    -- True for names inside a detail namespace.
    local function excludedScope(name)
        if type(name) ~= "string" then return false end
        for component in name:gmatch("[^:]+") do
            if component == "detail" then return true end
        end
        return false
    end

    -- The first location in a public header outside detail directories, if any.
    local function apiLocation(entity)
        for _, location in ipairs(entity.locations or {}) do
            if
                header(location.file)
                and public(location.file)
                and env.targetSet[location.file]
                and not location.file:match("/detail/")
            then
                return location
            end
        end
        return nil
    end

    local records = {}
    for _, category in ipairs({ "classes", "structs", "unions" }) do
        for _, record in ipairs(context[category] or {}) do
            if record.name ~= "" then records[record.name] = record end
        end
    end

    -- A record is public when it and every enclosing record are publicly accessible.
    local function publicRecord(name)
        local record = records[name]
        if not record then return false end
        if record.access ~= "" and record.access ~= "public" then return false end
        if record.enclosingRecord and record.enclosingRecord ~= "" then return publicRecord(record.enclosingRecord) end
        return true
    end

    -- The innermost known record whose name is a prefix scope of name.
    local function enclosingRecord(name)
        local scope = name
        while type(scope) == "string" do
            local separator = scope:match("^.*()::")
            if not separator then return nil end
            scope = scope:sub(1, separator - 1)
            if records[scope] then return scope end
        end
        return nil
    end

    -- True when an entity is reachable through the public API.
    local function publicEntity(entity)
        -- Member names are unqualified, so the owning record decides whether a member is in a detail scope.
        if excludedScope(entity.name) or excludedScope(entity.className) then return false end
        if entity.className and entity.className ~= "" then
            return entity.access == "public" and publicRecord(entity.className)
        end
        if entity.enclosingRecord and entity.enclosingRecord ~= "" then
            return publicRecord(entity.enclosingRecord) and (entity.access == "" or entity.access == "public")
        end
        local owner = enclosingRecord(entity.name)
        if owner then
            -- Only member callables and fields expose access in the Lua context.
            return entity.access == "public" and publicRecord(owner)
        end
        return true
    end

    local function hasText(value) return type(value) == "string" and value:find("%S") ~= nil end

    local sourceCache = {}

    local function explicitNamespace(entity)
        -- A compact namespace declaration creates prefix entries at the same source location.
        -- Only its final namespace is actually declared there.
        for _, location in ipairs(entity.locations or {}) do
            if header(location.file) and public(location.file) then
                local source = sourceCache[location.file]
                if not source then
                    source = vibe.readFile(location.file):value()
                    sourceCache[location.file] = source
                end
                local declaration = source:sub(location.start.byte + 1, location.start.byte + 256)
                local spelling = declaration:match("^%s*inline%s+namespace%s+([%w_:]+)")
                    or declaration:match("^%s*namespace%s+([%w_:]+)")
                if
                    spelling
                    and (entity.name == "::" .. spelling or entity.name:sub(-#spelling - 2) == "::" .. spelling)
                then
                    return true
                end
            end
        end
        return false
    end

    -- Names of @param or @tparam entries that have a description.
    local function documentedNames(entries)
        local names = {}
        for _, entry in ipairs(entries or {}) do
            if hasText(entry.description) then names[entry.name] = true end
        end
        return names
    end

    -- Add undocumented template parameters to missing, recursing into template template parameters.
    local function checkTemplateParameters(parameters, documented, inherited, missing, prefix)
        -- Unnamed parameters cannot be referenced by @tparam, so only named ones are required.
        for index, parameter in ipairs(parameters or {}) do
            local label = parameter.name ~= "" and parameter.name or ("#" .. index)
            if parameter.name ~= "" and not inherited[parameter.name] and not documented[parameter.name] then
                missing[#missing + 1] = "@tparam " .. prefix .. label
            end
            if parameter.kind == "template" then
                checkTemplateParameters(
                    parameter.templateParameters,
                    documented,
                    inherited,
                    missing,
                    prefix .. label .. "::"
                )
            end
        end
    end

    -- Template parameters of enclosing records, which members need not document again.
    local function inheritedTemplateNames(entity)
        local names = {}
        local owner = entity.className
        if not owner or owner == "" then owner = entity.enclosingRecord end
        if not owner or owner == "" then owner = enclosingRecord(entity.name) end
        while owner and records[owner] do
            for _, parameter in ipairs(records[owner].templateParameters or {}) do
                if parameter.name ~= "" then names[parameter.name] = true end
            end
            owner = records[owner].enclosingRecord
        end
        return names
    end

    -- Totals for the summary, overall and per kind.
    local violations = {}
    local eligible, complete = 0, 0
    local byKind = {}

    -- Check one entity and record it as complete or as a violation listing what is missing.
    local function check(kind, entity, callable, displayOwner)
        local location = apiLocation(entity)
        if not location or not publicEntity(entity) then return end
        if kind == "namespaces" and not explicitNamespace(entity) then return end
        -- Defaulted and deleted members have no behavior of their own to document.
        if callable and (entity.isDefaulted or entity.isDeleted) then return end
        local doc = entity.documentation or {}
        local missing = {}
        local hasReturn = false
        for _, tag in ipairs(doc.tags or {}) do
            if (tag.kind == "return" or tag.kind == "retval") and hasText(tag.description) then
                hasReturn = true
                break
            end
        end
        if not hasText(doc.brief) and not hasText(doc.description) and not (callable and hasReturn) then
            missing[#missing + 1] = "documentation (brief or description)"
        end
        local parameterDocs = documentedNames(doc.parameters)
        if callable then
            -- Unnamed parameters, such as the int of a postfix operator++, cannot be referenced by @param.
            for _, parameter in ipairs(entity.parameters or {}) do
                if parameter.name ~= "" and not parameterDocs[parameter.name] then
                    missing[#missing + 1] = "@param " .. parameter.name
                end
            end
            local returnsValue = not entity.isConstructor
                and not entity.isDestructor
                and not entity.isDeductionGuide
                and entity.returnType ~= ""
                and entity.returnType ~= "void"
            if returnsValue and not hasReturn then missing[#missing + 1] = "@return" end
        end
        if kind == "macros" then
            for _, parameter in ipairs(entity.parameters or {}) do
                if not parameterDocs[parameter] then missing[#missing + 1] = "@param " .. parameter end
            end
        end
        checkTemplateParameters(
            entity.templateParameters,
            documentedNames(doc.templateParameters),
            inheritedTemplateNames(entity),
            missing,
            ""
        )

        eligible = eligible + 1
        byKind[kind] = byKind[kind] or { total = 0, complete = 0 }
        byKind[kind].total = byKind[kind].total + 1
        if #missing == 0 then
            complete = complete + 1
            byKind[kind].complete = byKind[kind].complete + 1
        else
            local name = entity.name or "<anonymous>"
            if entity.className and entity.className ~= "" and not name:find("::", 1, true) then
                name = entity.className .. "::" .. name
            end
            if displayOwner then name = displayOwner .. "::" .. name end
            violations[#violations + 1] = {
                file = location.file or "<unknown>",
                line = location.start.line or 0,
                name = name,
                kind = kind,
                missing = missing,
            }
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
        "macros",
    }) do
        for _, entity in ipairs(context[category] or {}) do
            if entity.name ~= "" then check(category, entity, false) end
        end
    end
    for _, enumeration in ipairs(context.enums or {}) do
        if apiLocation(enumeration) and publicEntity(enumeration) then
            for _, entry in ipairs(enumeration.enumerators or {}) do
                check("enumerators", entry, false, enumeration.name)
            end
        end
    end
    for _, entity in ipairs(context.functions or {}) do
        check("functions", entity, true)
    end
    for _, entity in ipairs(context.memberFunctions or {}) do
        check("memberFunctions", entity, true)
    end

    table.sort(violations, function(a, b)
        if a.file ~= b.file then return a.file < b.file end
        if a.line ~= b.line then return a.line < b.line end
        return a.name < b.name
    end)

    for _, item in ipairs(violations) do
        vibe.message(
            "warn",
            string.format(
                "%s:%d: %s [%s] missing %s",
                item.file,
                item.line,
                item.name,
                item.kind,
                table.concat(item.missing, ", ")
            )
        )
    end
    vibe.message(
        "info",
        string.format(
            "Documentation completeness: %d/%d public declarations complete (%.1f%%)",
            complete,
            eligible,
            eligible > 0 and complete * 100 / eligible or 100
        )
    )
    vibe.message("info", string.format("Scanned %d files; %d declarations have violations", #files, #violations))
    for _, kind in ipairs({
        "namespaces",
        "classes",
        "structs",
        "unions",
        "concepts",
        "enums",
        "enumerators",
        "typeAliases",
        "variables",
        "macros",
        "functions",
        "memberFunctions",
    }) do
        local count = byKind[kind]
        if count then
            vibe.message("info", string.format("  %-16s %d/%d complete", kind, count.complete, count.total))
        end
    end

    return #violations == 0
end

return M
