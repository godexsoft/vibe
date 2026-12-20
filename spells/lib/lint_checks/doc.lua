-- doc: broken documentation, such as unknown @param names and unresolved references.
local M = { name = "doc", documentation = true }

function M.run(env)
    local files = env.targets
    local context = env.project:context()
    local args = env.args
    -- Each issue is a file location, the documented entity's name, and a message.
    local issues = {}
    local sourceCache, checkedComments = {}, {}

    local function add(location, name, message)
        -- Declarations from symbol files or discovered includes are not checked.
        if location and location.file and not env.targetSet[location.file] then return end
        local start = location and location.start or {}
        issues[#issues + 1] = {
            file = location and location.file or "<unknown>",
            line = start.line or 0,
            column = start.column or 0,
            name = name or "",
            message = message,
        }
    end

    -- Collect the names of parameters or template parameters, including nested template template parameters.
    local function names(entries, result)
        result = result or {}
        for _, entry in ipairs(entries or {}) do
            if type(entry) == "table" then
                if entry.name and entry.name ~= "" then result[entry.name] = true end
                names(entry.templateParameters, result)
            elseif type(entry) == "string" then
                result[entry] = true
            end
        end
        return result
    end

    -- Flag @see or @sa in the middle of a line. Each comment is checked once, since several entities can share it.
    local function checkInlineSee(doc, name)
        local location = doc.location
        if not location or not location.file or not location.start or not location["end"] then return end
        local key = location.file .. ":" .. location.start.byte
        if checkedComments[key] then return end
        checkedComments[key] = true
        local source = sourceCache[location.file]
        if not source then
            source = vibe.readFile(location.file):value()
            sourceCache[location.file] = source
        end
        local comment = source:sub(location.start.byte + 1, location["end"].byte)
        local lineNumber = location.start.line
        for line in (comment .. "\n"):gmatch("(.-)\n") do
            for position, prefix, command in line:gmatch("()([@\\])(s[ea]+%f[%A])") do
                if command == "see" or command == "sa" then
                    local before = line:sub(1, position - 1)
                        :gsub("^%s*/%*+!?", "")
                        :gsub("^%s*//[/!]?[ ]?", "")
                        :gsub("^%s*%*%s?", "")
                        :gsub("^%s+", "")
                    local backticks = select(2, before:gsub("`", ""))
                    if before ~= "" and backticks % 2 == 0 then
                        add(
                            {
                                file = location.file,
                                start = {
                                    line = lineNumber,
                                    column = position
                                        + (lineNumber == location.start.line and location.start.column - 1 or 0),
                                },
                            },
                            name,
                            "inline "
                                .. prefix
                                .. command
                                .. " starts a see-also paragraph; use @ref for an inline link"
                        )
                    end
                end
            end
            lineNumber = lineNumber + 1
        end
    end

    local records = {}
    for _, category in ipairs({ "classes", "structs", "unions" }) do
        for _, record in ipairs(context[category] or {}) do
            records[record.name] = record
        end
    end

    -- Template parameter names an entity can document: its own and those of its enclosing records.
    local function templateNames(entity)
        local result = names(entity.templateParameters)
        local owner = entity.className or entity.enclosingRecord
        local visited = {}
        while owner and owner ~= "" and records[owner] and not visited[owner] do
            visited[owner] = true
            local record = records[owner]
            names(record.templateParameters, result)
            owner = record.enclosingRecord
        end
        return result
    end

    -- Check that @param and @tparam names exist, and that a partly documented callable lists every parameter.
    local function checkDocs(entity, kind, parameterNames)
        local doc = entity.documentation
        if not doc then return end
        local name = entity.name or "<anonymous>"
        if entity.className and entity.className ~= "" and name:sub(1, 2) ~= "::" then
            name = entity.className .. "::" .. name
        end
        checkInlineSee(doc, name)

        local function check(entries, valid, command)
            for _, entry in ipairs(entries or {}) do
                if not valid[entry.name] then
                    add(
                        entry.location or doc.location or entity.locations and entity.locations[1],
                        name,
                        string.format("unknown @%s %s on %s", command, entry.name, kind)
                    )
                end
            end
        end

        check(doc.parameters, parameterNames or {}, "param")
        check(doc.templateParameters, templateNames(entity), "tparam")
        if parameterNames and #(doc.parameters or {}) > 0 then
            local documented = names(doc.parameters)
            for parameter in pairs(parameterNames) do
                if not documented[parameter] then
                    add(
                        doc.location or entity.locations and entity.locations[1],
                        name,
                        string.format("missing @param %s on %s", parameter, kind)
                    )
                end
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
        "files",
        "modules",
    }) do
        for _, entity in ipairs(context[category] or {}) do
            checkDocs(entity, category)
        end
    end
    for _, enumeration in ipairs(context.enums or {}) do
        for _, entry in ipairs(enumeration.enumerators or {}) do
            checkDocs(entry, "enumerator")
        end
    end
    for _, entity in ipairs(context.functions or {}) do
        checkDocs(entity, "function", names(entity.parameters))
    end
    for _, entity in ipairs(context.memberFunctions or {}) do
        checkDocs(entity, "member function", names(entity.parameters))
    end
    for _, entity in ipairs(context.macros or {}) do
        checkDocs(entity, "macro", names(entity.parameters))
    end
    for _, diagnostic in ipairs(context.documentationDiagnostics or {}) do
        add(diagnostic.location, "documentation", diagnostic.message)
    end

    table.sort(issues, function(a, b)
        if a.file ~= b.file then return a.file < b.file end
        if a.line ~= b.line then return a.line < b.line end
        if a.column ~= b.column then return a.column < b.column end
        if a.name ~= b.name then return a.name < b.name end
        return a.message < b.message
    end)
    for _, issue in ipairs(issues) do
        vibe.message(
            "warn",
            string.format("%s:%d:%d: %s: %s", issue.file, issue.line, issue.column, issue.name, issue.message)
        )
    end
    vibe.message("info", string.format("Scanned %d files; found %d broken documentation item(s)", #files, #issues))
    return #issues == 0
end

return M
