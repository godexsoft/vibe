-- Emit the Doxygen XML subset consumed by Znai's include-doxygen-doc nodes.
-- Types are spelled the way Doxygen spells them (`Type< Arg > const &`), and a name that resolves
-- to a documented record or member type is linked, because Znai selects an overload by that
-- spelling: it joins the text around each link with a space, as in `copack < Ts... > const &`.
-- Example: vibe cast xml-doc paths=include output=output/xml
-- `strip` lists the path prefixes removed from locations, the input paths by default.
-- `predefined` lists macros to expand in declarations, as Doxygen's PREDEFINED does, separated
-- by `;`: predefined="DEDUCED_RETURN(x)=decltype(auto)".
assert(vibe, "Vibe Lua API is unavailable")
local args = vibe.args or {}
local input = args.paths or "src"
local output = args.output or "output/xml"
local paths = {}
for path in input:gmatch("[^:]+") do
    paths[#paths + 1] = path
end
if #paths == 0 then vibe.log.fatal("No XML input paths") end
local strip = {}
for path in (args.strip or input):gmatch("[^:]+") do
    strip[#strip + 1] = (path:gsub("^%./", ""):gsub("^%.%./", ""):gsub("/+$", ""))
end

local function check(result)
    if result:has_error() then error(result:error()) end
end

local found = vibe.files.find(paths, { ".*\\.(h|hh|hpp|hxx|ipp|c|cc|cpp|cxx)$" })
if found:has_error() then vibe.log.fatal(found:error()) end
local files = found:value()
if #files == 0 then vibe.log.fatal("No C or C++ source files found") end
local projectResult = vibe.project(files)
if projectResult:has_error() then vibe.log.fatal(projectResult:error()) end
local project = projectResult:value()
local context = project:context()

-- Macros ------------------------------------------------------------------------------------

local macros = {}
for definition in (args.predefined or ""):gmatch("[^;]+") do
    local name, params, replacement = definition:match("^%s*([%a_][%w_]*)%s*(%b())%s*=(.*)$")
    if not name then
        name, replacement = definition:match("^%s*([%a_][%w_]*)%s*=(.*)$")
    end
    if name then
        local names = {}
        for parameter in (params or ""):sub(2, -2):gmatch("[^,%s]+") do
            names[#names + 1] = parameter
        end
        macros[#macros + 1] = { name = name, params = params and names, replacement = replacement }
    end
end

-- The arguments of a macro call, split at the commas outside any brackets.
local function arguments(list)
    local result, depth, start = {}, 0, 1
    for i = 1, #list do
        local c = list:sub(i, i)
        if c == "(" or c == "[" or c == "{" or c == "<" then
            depth = depth + 1
        elseif c == ")" or c == "]" or c == "}" or c == ">" then
            depth = depth - 1
        elseif c == "," and depth == 0 then
            result[#result + 1] = list:sub(start, i - 1)
            start = i + 1
        end
    end
    result[#result + 1] = list:sub(start)
    return result
end

-- Apply the predefined macros to declaration text.
local function expand(text)
    if type(text) ~= "string" or #macros == 0 then return text end
    for _, macro in ipairs(macros) do
        local pattern = "%f[%w_]" .. macro.name .. "%f[^%w_]"
        if macro.params then
            text = text:gsub(pattern .. "%s*(%b())", function(call)
                local values, replacement = arguments(call:sub(2, -2)), macro.replacement
                for index, parameter in ipairs(macro.params) do
                    local value = parameter == "..." and call:sub(2, -2) or values[index] or ""
                    local placeholder = parameter == "..." and "__VA_ARGS__" or parameter
                    replacement = replacement:gsub(
                        "%f[%w_]" .. placeholder:gsub("%p", "%%%0") .. "%f[^%w_]",
                        (value:gsub("%%", "%%%%"))
                    )
                end
                return replacement
            end)
        else
            text = text:gsub(pattern, (macro.replacement:gsub("%%", "%%%%")))
        end
    end
    return text
end

-- Expand macros in every field of a declaration that Doxygen would print.
local function expandItem(item)
    for _, field in ipairs({ "returnType", "type", "targetType", "initializer", "exceptionSpecification" }) do
        item[field] = expand(item[field])
    end
    for _, parameter in ipairs(item.parameters or {}) do
        parameter.type = expand(parameter.type)
        parameter.defaultValue = expand(parameter.defaultValue)
    end
end

if #macros > 0 then
    for _, set in ipairs({ "memberFunctions", "functions", "variables", "typeAliases" }) do
        for _, item in ipairs(context[set] or {}) do
            expandItem(item)
        end
    end
end

-- Text --------------------------------------------------------------------------------------

-- Escape text for XML content and attribute values.
local function xml(value)
    return (
        tostring(value or "")
            :gsub("&", "&amp;")
            :gsub("<", "&lt;")
            :gsub(">", "&gt;")
            :gsub("\"", "&quot;")
            :gsub("'", "&apos;")
    )
end

local function tag(name, value) return "<" .. name .. ">" .. xml(value) .. "</" .. name .. ">" end

local function bare(name) return ((name or ""):gsub("^::", "")) end

-- Respell a type as Doxygen writes it: `X< A, B >`, `X<::y >`, `X<>`, `T const &`, `Args &&...`.
-- String and character literals are copied unchanged; a `<` opens template arguments only after
-- a name, so comparisons inside expressions keep their spelling.
local function doxSpell(text)
    text = (text or ""):gsub("%s+", " "):gsub("^ ", ""):gsub(" $", "")
    local out, open = {}, 0
    local i, n = 1, #text

    local function last() return out[#out] or "" end

    local function nextVisible(from)
        local j = from
        while text:sub(j, j) == " " do
            j = j + 1
        end
        return text:sub(j, j)
    end

    while i <= n do
        local c = text:sub(i, i)
        if c == "\"" or c == "'" then
            local j = i + 1
            while j <= n and text:sub(j, j) ~= c do
                if text:sub(j, j) == "\\" then j = j + 1 end
                j = j + 1
            end
            out[#out + 1] = text:sub(i, j)
            i = j + 1
        elseif c == "<" and last():match("[%w_]") and not text:sub(i + 1, i + 1):match("[<=]") then
            open = open + 1
            out[#out + 1] = "<"
            local following = nextVisible(i + 1)
            if following ~= ">" and following ~= ":" then out[#out + 1] = " " end
            i = i + 1
            while text:sub(i, i) == " " do
                i = i + 1
            end
        elseif c == ">" and open > 0 and last() ~= "-" then
            open = open - 1
            while last() == " " do
                out[#out] = nil
            end
            if last() ~= "<" and last() ~= ")" then out[#out + 1] = " " end
            out[#out + 1] = ">"
            i = i + 1
        elseif c == "," then
            while last() == " " do
                out[#out] = nil
            end
            out[#out + 1] = ", "
            i = i + 1
            while text:sub(i, i) == " " do
                i = i + 1
            end
        elseif c == "&" or c == "*" then
            local j = i
            while text:sub(j, j):match("[&*]") do
                j = j + 1
            end
            if last():match("[%w_>%.]") then out[#out + 1] = " " end
            out[#out + 1] = text:sub(i, j - 1)
            i = j
        elseif c == " " then
            if last() ~= " " then out[#out + 1] = " " end
            i = i + 1
        else
            out[#out + 1] = c
            i = i + 1
        end
    end
    return (table.concat(out):gsub("  +", " "):gsub("^ ", ""):gsub(" $", ""))
end

-- Split `a::b<c::d>::name` into its scope and last component, keeping template arguments and
-- an operator's own spelling (`operator<`, `operator::x`) whole.
local function splitScope(name)
    name = bare(name)
    local operator = name:find("operator[^%w_]") or name:find("operator$")
    local scan = name
    if operator and (operator == 1 or name:sub(operator - 2, operator - 1) == "::") then
        if operator == 1 then return nil, name end
        return name:sub(1, operator - 3), name:sub(operator)
    end
    local depth, split = 0, nil
    local i = 1
    while i <= #scan do
        local c = scan:sub(i, i)
        if c == "<" or c == "(" then
            depth = depth + 1
        elseif c == ">" or c == ")" then
            depth = depth - 1
        elseif c == ":" and depth == 0 and scan:sub(i + 1, i + 1) == ":" then
            split = i
            i = i + 1
        end
        i = i + 1
    end
    if not split then return nil, name end
    return name:sub(1, split - 1), name:sub(split + 2)
end

-- Remove template argument lists, including nested ones.
local function stripArgs(name)
    local stripped
    repeat
        stripped = name
        name = name:gsub("%b<>", "")
    until name == stripped
    return name
end

-- Drop the first matching strip= prefix from a path.
local function relative(file)
    for _, prefix in ipairs(strip) do
        local at = file:find(prefix .. "/", 1, true)
        if at then return file:sub(at + #prefix + 1) end
    end
    return file
end

-- A <location> element for the item's first location.
local function location(item)
    local range = item.locations and item.locations[1] or item.location
    if not range or not range.file then return "" end
    return "<location file=\""
        .. xml(relative(range.file))
        .. "\" line=\""
        .. xml(range.start and range.start.line or 1)
        .. "\" column=\""
        .. xml(range.start and range.start.column or 1)
        .. "\"/>"
end

-- Descriptions ------------------------------------------------------------------------------

-- Links the names in a code span, as Doxygen does; set once the names are known.
local linkCode

-- Escape prose, turning `code` spans into <computeroutput>, linked when a scope is given.
local function inline(text, scope)
    local out, position = {}, 1
    for start, code, finish in text:gmatch("()`([^`]+)`()") do
        out[#out + 1] = xml(text:sub(position, start - 1))
        out[#out + 1] = "<computeroutput>"
            .. (scope and linkCode and linkCode(code, scope) or xml(code))
            .. "</computeroutput>"
        position = finish
    end
    out[#out + 1] = xml(text:sub(position))
    return table.concat(out)
end

-- A fenced code block as a <programlisting>.
local function program(lines)
    local result = { "<programlisting>" }
    for _, line in ipairs(lines) do
        result[#result + 1] = "<codeline><highlight class=\"normal\">" .. xml(line) .. "</highlight></codeline>"
    end
    result[#result + 1] = "</programlisting>"
    return table.concat(result)
end

-- Paragraphs, `-` lists and fenced code, which is what the comments use of Markdown.
local function para(text, scope)
    if not text or text == "" then return "" end
    local blocks, prose, items, code = {}, {}, nil, nil

    local function flush()
        if #prose > 0 then blocks[#blocks + 1] = "<para>" .. inline(table.concat(prose, " "), scope) .. "</para>" end
        prose = {}
        if items then
            local list = { "<para><itemizedlist>" }
            for _, item in ipairs(items) do
                list[#list + 1] = "<listitem><para>" .. inline(item, scope) .. "</para></listitem>"
            end
            list[#list + 1] = "</itemizedlist></para>"
            blocks[#blocks + 1] = table.concat(list)
            items = nil
        end
    end

    for line in (text:gsub("\r\n", "\n") .. "\n"):gmatch("(.-)\n") do
        if code then
            if line:match("^%s*```") then
                blocks[#blocks + 1] = "<para>" .. program(code) .. "</para>"
                code = nil
            else
                code[#code + 1] = line
            end
        elseif line:match("^%s*```") then
            flush()
            code = {}
        elseif not line:match("%S") then
            flush()
        elseif line:match("^%s*[-*] ") then
            if #prose > 0 then flush() end
            items = items or {}
            items[#items + 1] = line:gsub("^%s*[-*] ", "")
        elseif items and line:match("^%s+%S") then
            items[#items] = items[#items] .. " " .. line:gsub("^%s+", "")
        else
            if items then flush() end
            prose[#prose + 1] = line:gsub("^%s+", "")
        end
    end
    if code then blocks[#blocks + 1] = "<para>" .. program(code) .. "</para>" end
    flush()
    return table.concat(blocks)
end

local function parameterList(kind, values, scope)
    if not values or #values == 0 then return "" end
    -- Doxygen lists parameters as the comment documents them; the document keys them by name.
    local ordered = {}
    for index, entry in ipairs(values) do
        ordered[index] = { entry = entry, index = index }
    end
    table.sort(ordered, function(a, b)
        local x = a.entry.location and a.entry.location.start and a.entry.location.start.byte
        local y = b.entry.location and b.entry.location.start and b.entry.location.start.byte
        if x and y and x ~= y then return x < y end
        return a.index < b.index
    end)
    local result = { "<parameterlist kind=\"" .. kind .. "\">" }
    for _, sorted in ipairs(ordered) do
        local entry = sorted.entry
        result[#result + 1] = "<parameteritem><parameternamelist><parametername>"
            .. xml(entry.name)
            .. "</parametername></parameternamelist><parameterdescription>"
            .. para(entry.description, scope)
            .. "</parameterdescription></parameteritem>"
    end
    result[#result + 1] = "</parameterlist>"
    return table.concat(result)
end

local sectionKinds = {
    ["return"] = "return",
    returns = "return",
    retval = "retval",
    throws = "exception",
    throw = "exception",
    exception = "exception",
    note = "note",
    warning = "warning",
    see = "see",
    sa = "see",
    pre = "pre",
    post = "post",
    since = "since",
}
-- Doxygen gives these their own cross-reference sections.
local xrefTitles = { deprecated = "Deprecated", todo = "Todo" }
local xrefCounts = {}

-- Doxygen holds a parameter list in a paragraph of its own.
local function paraWrap(text) return text ~= "" and "<para>" .. text .. "</para>" or "" end

local function byteOf(range) return range and range.start and range.start.byte or nil end

-- The earliest source byte among documented entries, used to order description sections.
local function firstByte(values)
    local first
    for _, entry in ipairs(values or {}) do
        local byte = byteOf(entry.location)
        if byte and (not first or byte < first) then first = byte end
    end
    return first
end

-- The detailed description keeps the comment's order: prose, then each section and parameter
-- list where the comment first writes it.
local function descriptions(doc, scope)
    doc = doc or {}
    -- Doxygen reads a one-line `///` or `///<` comment as a brief; Vibe keeps it as details.
    local brief, description = doc.brief, doc.description
    if (not brief or brief == "") and description and not description:find("\n") then
        brief, description = description, nil
    end
    local blocks = {}

    local function add(byte, text)
        if text ~= "" then blocks[#blocks + 1] = { byte = byte or math.huge, index = #blocks, text = text } end
    end

    add(description and (byteOf(doc.descriptionLocation) or -1) or nil, para(description, scope))
    add(firstByte(doc.templateParameters), paraWrap(parameterList("templateparam", doc.templateParameters, scope)))
    add(firstByte(doc.parameters), paraWrap(parameterList("param", doc.parameters, scope)))
    for _, entry in ipairs(doc.tags or {}) do
        local kind = sectionKinds[entry.kind]
        local title = xrefTitles[entry.kind]
        local byte = byteOf(entry.location)
        if title then
            xrefCounts[entry.kind] = (xrefCounts[entry.kind] or 0) + 1
            add(
                byte,
                "<para><xrefsect id=\""
                    .. entry.kind
                    .. "_1_"
                    .. entry.kind
                    .. string.format("%06d", xrefCounts[entry.kind])
                    .. "\"><xreftitle>"
                    .. title
                    .. "</xreftitle><xrefdescription>"
                    .. para(entry.description, scope)
                    .. "</xrefdescription></xrefsect></para>"
            )
        elseif kind == "exception" and entry.name and entry.name ~= "" then
            add(
                byte,
                paraWrap(
                    "<parameterlist kind=\"exception\"><parameteritem><parameternamelist><parametername>"
                        .. xml(entry.name)
                        .. "</parametername></parameternamelist><parameterdescription>"
                        .. para(entry.description, scope)
                        .. "</parameterdescription></parameteritem></parameterlist>"
                )
            )
        elseif kind then
            add(
                byte,
                "<para><simplesect kind=\"" .. kind .. "\">" .. para(entry.description, scope) .. "</simplesect></para>"
            )
        end
    end
    table.sort(blocks, function(a, b)
        if a.byte ~= b.byte then return a.byte < b.byte end
        return a.index < b.index
    end)
    local detail = {}
    for _, block in ipairs(blocks) do
        detail[#detail + 1] = block.text
    end
    return "<briefdescription>"
        .. para(brief, scope)
        .. "</briefdescription>"
        .. "<detaileddescription>"
        .. table.concat(detail)
        .. "</detaileddescription>"
end

-- Compounds and members ---------------------------------------------------------------------

local compounds, byName = {}, {}

-- Doxygen names a primary class template without its parameters.
local function compoundName(raw, item)
    local name = bare(raw)
    if item and item.templateKind == "primary" and item.templateParameters and #item.templateParameters > 0 then
        name = name:gsub("<.*>$", "")
    end
    return doxSpell(name)
end

-- Find or create the compound for a name. A real record replaces a namespace guessed from a scope.
local function addCompound(kind, item, name)
    name = compoundName(name or item.name, item)
    if name == "" then return nil end
    local existing = byName[name]
    if existing then
        if existing.kind == "namespace" and kind ~= "namespace" then
            existing.kind, existing.item = kind, item
        end
        return existing
    end
    local record = { kind = kind, item = item, name = name, members = {} }
    compounds[#compounds + 1] = record
    byName[name] = record
    return record
end

-- Every namespace and record is a compound.
for _, entry in ipairs({
    { "namespace", context.namespaces },
    { "class", context.classes },
    { "struct", context.structs },
    { "union", context.unions },
    { "concept", context.concepts },
}) do
    for _, item in ipairs(entry[2] or {}) do
        addCompound(entry[1], item)
    end
end

-- The compound a scope names: itself, its primary template, or the nearest enclosing one.
local function ownerFor(scope)
    while scope and scope ~= "" do
        local spelled = doxSpell(scope)
        local found = byName[spelled] or byName[stripArgs(spelled)]
        if found then return found end
        scope = splitScope(scope)
    end
    return nil
end

-- Attach a member to the compound its scope names. Members without a scope belong to a file
-- compound; members of unknown non-template scopes create a namespace compound.
local function addMember(kind, item, scope, short)
    if not scope or scope == "" then
        local range = item.locations and item.locations[1] or item.location
        if not range or not range.file then return end
        local fileName = relative(range.file)
        local owner = addCompound("file", { name = fileName, locations = { range } }, fileName)
        owner.members[#owner.members + 1] = { kind = kind, item = item, name = short, short = short, owner = owner }
        return
    end
    local owner = ownerFor(scope)
    if not owner then
        if scope:find("<", 1, true) then return end
        owner = addCompound("namespace", { name = scope }, scope)
    end
    owner.members[#owner.members + 1] = {
        kind = kind,
        item = item,
        name = owner.name .. "::" .. short,
        short = short,
        owner = owner,
    }
end

for _, item in ipairs(context.memberFunctions or {}) do
    addMember("function", item, bare(item.className), item.name)
end

-- A friend defined in a record body is Doxygen's member of that record, of kind `friend`, and
-- not of the namespace that holds it; one declared there and defined outside is both.
local friends = {}
for _, set in ipairs({ context.classes, context.structs, context.unions }) do
    for _, record in ipairs(set or {}) do
        for _, declaration in ipairs(record.friends or {}) do
            local range = declaration.location
            if range and range.file then
                friends[range.file] = friends[range.file] or {}
                table.insert(friends[range.file], { range = range, record = record })
            end
        end
    end
end

-- The record whose friend declaration contains range, if any.
local function befriending(range)
    for _, entry in ipairs(range and range.file and friends[range.file] or {}) do
        if range.start.byte >= entry.range.start.byte and range.start.byte <= entry.range["end"].byte then
            return entry.record
        end
    end
    return nil
end

for _, item in ipairs(context.functions or {}) do
    local scope, short = splitScope(item.name)
    local outside = #(item.locations or {}) == 0
    local record
    for _, range in ipairs(item.locations or {}) do
        local found = befriending(range)
        if found then
            record = record or found
        else
            outside = true
        end
    end
    if record then addMember("friend", item, compoundName(record.name, record), short) end
    if outside then addMember("function", item, scope, short) end
end
for _, entry in ipairs({
    { "typedef", context.typeAliases },
    { "variable", context.variables },
    { "enum", context.enums },
}) do
    for _, item in ipairs(entry[2] or {}) do
        local scope, short = splitScope(item.name)
        addMember(entry[1], item, scope, short)
    end
end

-- Members follow their declarations in the owner's body, as Doxygen lists them, rather than
-- wherever an out-of-line definition happens to come first.
local function declaredAt(member)
    local locations = member.item.locations or {}
    local body = member.owner.item and member.owner.item.locations and member.owner.item.locations[1]
    for _, range in ipairs(locations) do
        if
            body
            and range.file == body.file
            and range.start
            and body.start
            and body["end"]
            and range.start.byte >= body.start.byte
            and range.start.byte <= body["end"].byte
        then
            return range
        end
    end
    return locations[1]
end

-- Order members by file, then by position.
local function sourceOrder(a, b)
    local x, y = declaredAt(a), declaredAt(b)
    local ax, by = x and x.file or "", y and y.file or ""
    if ax ~= by then return ax < by end
    local al, bl = x and x.start and x.start.byte or 0, y and y.start and y.start.byte or 0
    return al < bl
end

table.sort(compounds, function(a, b) return a.name == b.name and a.kind < b.kind or a.name < b.name end)

-- Doxygen links a name it can resolve to a documented record or member type.
local linkable = {}
local linkableKinds = { class = true, struct = true, union = true }
for number, compound in ipairs(compounds) do
    compound.id = "vibe_" .. number
    if linkableKinds[compound.kind] then linkable[compound.name] = { id = compound.id, kind = "compound" } end
    table.sort(compound.members, sourceOrder)
    for indexNumber, member in ipairs(compound.members) do
        member.id = compound.id .. "_1a" .. indexNumber
        -- Doxygen leaves an alias template unlinked: `detail::_as_pack_arg_t< T >`.
        local params = member.item.templateParameters
        if member.kind == "typedef" and not (params and #params > 0) then
            linkable[member.name] = linkable[member.name] or { id = member.id, kind = "member" }
        end
    end
end
-- Words that are never linked.
local keywords = {}
for word in
    ([[alignas alignof auto bool char char8_t char16_t char32_t class const consteval
    constexpr constinit decltype double enum explicit false float friend inline int long mutable
    noexcept not and or nullptr operator requires short signed sizeof static struct template this
    true typename union unsigned void volatile wchar_t]]):gmatch("%S+")
do
    keywords[word] = true
end

-- Scopes to search for names used in a compound, innermost first, ending with the global scope.
local function scopesOf(compound)
    if compound and compound.kind == "file" then return { "" } end
    local scopes, scope =
        {}, compound and compound.kind ~= "namespace" and compound.name or compound and compound.name or nil
    while scope and scope ~= "" do
        scopes[#scopes + 1] = scope
        scope = splitScope(scope)
    end
    scopes[#scopes + 1] = ""
    return scopes
end

-- Names of the template parameters of the given items, which are never linked.
local function templateNames(...)
    local names = {}
    for _, item in ipairs({ ... }) do
        for _, parameter in ipairs(item and item.templateParameters or {}) do
            if parameter.name and parameter.name ~= "" then names[parameter.name] = true end
        end
    end
    return names
end

-- Resolve a name, written relative to any of scopes, to a link target.
local canonicalNames = {}
local function canonical(name)
    if canonicalNames[name] == nil then
        local resolved = project:resolveType(name)
        canonicalNames[name] = resolved and bare(resolved.name) or false
    end
    return canonicalNames[name]
end

local function resolve(run, scopes, tparams, names)
    names = names or linkable
    if run:find("^::") then return names[run:sub(3)] or names[canonical(run)] end
    local head = run:match("^[^:]+")
    if not head or keywords[head] or tparams[head] then return nil end
    for _, scope in ipairs(scopes) do
        local qualified = scope == "" and "::" .. run or "::" .. scope .. "::" .. run
        local target = names[bare(qualified)] or names[canonical(qualified)]
        if target then return target end
    end
    return nil
end

-- Spell a type as Doxygen does and link the names in it.
local function link(text, scopes, tparams)
    text = doxSpell(text)
    local out, position = {}, 1
    for start, run, finish in text:gmatch("()([%a_:][%w_:]*)()") do
        out[#out + 1] = xml(text:sub(position, start - 1))
        local before = text:sub(start - 1, start - 1)
        local target = before ~= "." and before ~= "\"" and resolve(run, scopes, tparams)
        if target then
            out[#out + 1] = "<ref refid=\""
                .. target.id
                .. "\" kindref=\""
                .. target.kind
                .. "\">"
                .. xml(run)
                .. "</ref>"
        else
            out[#out + 1] = xml(run)
        end
        position = finish
    end
    out[#out + 1] = xml(text:sub(position))
    return table.concat(out)
end

-- In prose Doxygen also links the documented functions and variables a code span names.
local describable = setmetatable({}, { __index = linkable })
for _, compound in ipairs(compounds) do
    for _, member in ipairs(compound.members) do
        if member.kind ~= "typedef" and not describable[member.name] then
            describable[member.name] = { id = member.id, kind = "member" }
        end
    end
end

linkCode = function(code, scope)
    local out, position = {}, 1
    for start, run, finish in code:gmatch("()([%a_:][%w_:]*)()") do
        out[#out + 1] = xml(code:sub(position, start - 1))
        local before = code:sub(start - 1, start - 1)
        local target = before ~= "." and before ~= ">" and resolve(run, scope.scopes, scope.tparams, describable)
        out[#out + 1] = target
                and ("<ref refid=\"" .. target.id .. "\" kindref=\"" .. target.kind .. "\">" .. xml(run) .. "</ref>")
            or xml(run)
        position = finish
    end
    out[#out + 1] = xml(code:sub(position))
    return table.concat(out)
end

-- Doxygen's shapes: `typename T`; `typename...` named `Ts`; a constrained or non-type parameter
-- as its type, named; a template template parameter as `template< ... > typename`, named.
local function templateParams(item, scopes, tparams)
    local params = item and item.templateParameters or {}
    if #params == 0 then return "" end
    local result = { "<templateparamlist>" }
    for _, parameter in ipairs(params) do
        local keyword = (parameter.qualifier and parameter.qualifier ~= "") and parameter.qualifier or "typename"
        local name = parameter.name or ""
        local written, named
        if parameter.kind == "template" then
            local inner = {}
            for _, nested in ipairs(parameter.templateParameters or {}) do
                local nestedKeyword = (nested.qualifier and nested.qualifier ~= "") and nested.qualifier
                    or nested.type ~= "" and nested.type
                    or "typename"
                inner[#inner + 1] = nestedKeyword
                    .. (nested.isPack and "..." or "")
                    .. ((nested.name or "") ~= "" and " " .. nested.name or "")
            end
            written =
                xml("template< " .. table.concat(inner, ", ") .. " > " .. keyword .. (parameter.isPack and "..." or ""))
            named = true
        elseif parameter.kind == "type" then
            if parameter.isPack then
                written, named = xml(keyword .. "..."), true
            else
                written = xml(name ~= "" and keyword .. " " .. name or keyword)
            end
        else
            written = link((parameter.type or "") .. (parameter.isPack and "..." or ""), scopes, tparams)
            named = true
        end
        local entry = "<param><type>" .. written .. "</type>"
        if named and name ~= "" then entry = entry .. tag("declname", name) .. tag("defname", name) end
        if parameter.defaultValue and parameter.defaultValue ~= "" then
            entry = entry .. tag("defval", parameter.defaultValue)
        end
        result[#result + 1] = entry .. "</param>"
    end
    result[#result + 1] = "</templateparamlist>"
    return table.concat(result)
end

-- The name a definition is written under: a class template carries its parameters.
local function displayName(compound)
    local params = compound.item and compound.item.templateParameters or {}
    if compound.kind == "namespace" or #params == 0 or compound.name:find("<", 1, true) then return compound.name end
    local names = {}
    for _, parameter in ipairs(params) do
        names[#names + 1] = parameter.name
    end
    return compound.name .. "< " .. table.concat(names, ", ") .. " >"
end

-- "plain" for noexcept, "conditional" with its expression, or nil when not noexcept.
local function noexceptOf(specification)
    specification = (specification or ""):gsub("%s+", " ")
    if specification == "noexcept" or specification == "noexcept(true)" then return "plain", nil end
    local expression = specification:match("^noexcept ?%((.*)%)$")
    if expression and expression ~= "false" then return "conditional", expression end
    return nil, nil
end

-- A parameter as written in <argsstring>.
local function parameterText(parameter)
    local written = doxSpell(parameter.type)
    if parameter.name and parameter.name ~= "" then
        -- Doxygen glues a name to `&`, `*` and `&&...`, and spaces it from a pack `X...`.
        local glued = written:match("[&*]$") or written:match("[&*]%.%.%.$")
        written = written .. (glued and "" or " ") .. parameter.name
    end
    if parameter.defaultValue and parameter.defaultValue ~= "" then
        written = written .. "=" .. doxSpell(parameter.defaultValue)
    end
    return written
end

-- The <type> text of a member: return type, alias target, or variable type.
local function memberType(kind, item)
    if kind == "function" or kind == "friend" then
        if item.isConstructor or item.isDestructor then return item.isConstexpr and "constexpr" or "" end
        if item.isConversion or item.isDeductionGuide then return "" end
        return (kind == "friend" and "friend " or "") .. (item.returnType or "")
    elseif kind == "typedef" then
        return item.targetType or ""
    elseif kind == "variable" then
        return item.type or ""
    end
    return ""
end

local function yes(value) return value and "yes" or "no" end

-- The <memberdef> element for one member.
local function memberXml(member)
    local item, kind = member.item, member.kind
    local owner = member.owner
    local scopes = scopesOf(owner)
    local tparams = templateNames(item, owner.item)
    local access = (item.access and item.access ~= "") and item.access or "public"
    local attributes = {
        "kind=\"" .. kind .. "\"",
        "id=\"" .. member.id .. "\"",
        "prot=\"" .. xml(access) .. "\"",
        "static=\"" .. yes(item.isStatic) .. "\"",
    }
    if item.isConstexpr then attributes[#attributes + 1] = "constexpr=\"yes\"" end
    local callable = kind == "function" or kind == "friend"
    local noexcept, expression
    if callable then
        noexcept, expression = noexceptOf(item.exceptionSpecification)
        attributes[#attributes + 1] = "const=\"" .. yes(item.isConst) .. "\""
        attributes[#attributes + 1] = "explicit=\""
            .. yes(item.explicitSpecifier and item.explicitSpecifier ~= "")
            .. "\""
        if noexcept then attributes[#attributes + 1] = "noexcept=\"yes\"" end
        if expression then attributes[#attributes + 1] = "noexceptexpression=\"" .. xml(expression) .. "\"" end
        attributes[#attributes + 1] = "virt=\""
            .. (item.isPureVirtual and "pure-virtual" or item.isVirtual and "virtual" or "non-virtual")
            .. "\""
    end
    local out = { "<memberdef " .. table.concat(attributes, " ") .. ">" }
    out[#out + 1] = templateParams(item, scopes, tparams)
    local writtenType = memberType(kind, item)
    out[#out + 1] = "<type>" .. link(writtenType, scopes, tparams) .. "</type>"
    local qualified = (kind == "friend" or owner.kind == "file") and member.short
        or displayName(owner) .. "::" .. member.short
    if kind == "typedef" then
        out[#out + 1] = tag("definition", "using " .. qualified .. " = " .. (item.targetType or ""))
    else
        local spelled = doxSpell(writtenType)
        out[#out + 1] = tag("definition", (spelled ~= "" and spelled .. " " or "") .. qualified)
    end
    local argsstring = ""
    if callable then
        local texts = {}
        for _, parameter in ipairs(item.parameters or {}) do
            texts[#texts + 1] = parameterText(parameter)
        end
        if item.isVariadic then texts[#texts + 1] = "..." end
        argsstring = "(" .. table.concat(texts, ", ") .. ")"
        if item.isConst then argsstring = argsstring .. " const" end
        if item.isVolatile then argsstring = argsstring .. " volatile" end
        if item.refQualifier and item.refQualifier ~= "" then argsstring = argsstring .. " " .. item.refQualifier end
        if noexcept == "plain" then argsstring = argsstring .. " noexcept" end
        if item.isOverride then argsstring = argsstring .. " override" end
        if item.isPureVirtual then argsstring = argsstring .. "=0" end
        if item.isDefaulted then argsstring = argsstring .. "=default" end
        if item.isDeleted then argsstring = argsstring .. "=delete" end
        if item.isDeductionGuide and item.returnType and item.returnType ~= "" then
            argsstring = argsstring .. " -> " .. doxSpell(item.returnType)
        end
    end
    out[#out + 1] = tag("argsstring", argsstring)
    out[#out + 1] = tag("name", member.short) .. tag("qualifiedname", member.name)
    if kind == "variable" and item.initializer and item.initializer ~= "" then
        local initializer = item.initializer:gsub("%s+", " ")
        if not initializer:match("^=") then initializer = "= " .. initializer end
        out[#out + 1] = tag("initializer", initializer)
    end
    for _, parameter in ipairs(callable and item.parameters or {}) do
        local entry = "<param><type>" .. link(parameter.type, scopes, tparams) .. "</type>"
        if parameter.name and parameter.name ~= "" then entry = entry .. tag("declname", parameter.name) end
        if parameter.defaultValue and parameter.defaultValue ~= "" then
            entry = entry .. "<defval>" .. link(parameter.defaultValue, scopes, tparams) .. "</defval>"
        end
        out[#out + 1] = entry .. "</param>"
    end
    for _, clause in ipairs(item.requiresClauses or {}) do
        out[#out + 1] = "<requiresclause>" .. link(clause, scopes, tparams) .. "</requiresclause>"
    end
    out[#out + 1] = descriptions(item.documentation, { scopes = scopes, tparams = tparams })
        .. location(item)
        .. "</memberdef>"
    return table.concat(out)
end

-- The <sectiondef> kind a member belongs to, such as public-func or var.
local function sectionOf(compound, member)
    local item = member.item
    if compound.kind == "namespace" or compound.kind == "file" then
        return member.kind == "variable" and "var"
            or member.kind == "typedef" and "typedef"
            or member.kind == "enum" and "enum"
            or "func"
    end
    if member.kind == "friend" then return "friend" end
    local access = (item.access and item.access ~= "") and item.access or "public"
    local kind = member.kind == "function" and "func" or member.kind == "variable" and "attrib" or "type"
    if item.isStatic and kind ~= "type" then kind = "static-" .. kind end
    return access .. "-" .. kind
end

-- Write one XML file per compound and the index that lists them all.
local xmlHeader = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
local index = { xmlHeader, "<doxygenindex version=\"1.12.0\" xml:lang=\"en-US\">" }
for _, compound in ipairs(compounds) do
    local scopes = scopesOf(compound)
    local body = {
        xmlHeader,
        "<doxygen version=\"1.12.0\" xml:lang=\"en-US\">",
        "<compounddef id=\"" .. compound.id .. "\" kind=\"" .. compound.kind .. "\" language=\"C++\" prot=\"public\">",
        tag("compoundname", compound.name),
        templateParams(compound.item, scopes, templateNames(compound.item)),
    }
    local sections, keys = {}, {}
    for _, member in ipairs(compound.members) do
        local key = sectionOf(compound, member)
        if not sections[key] then
            sections[key] = {}
            keys[#keys + 1] = key
        end
        sections[key][#sections[key] + 1] = memberXml(member)
    end
    table.sort(keys)
    for _, key in ipairs(keys) do
        body[#body + 1] = "<sectiondef kind=\"" .. xml(key) .. "\">" .. table.concat(sections[key]) .. "</sectiondef>"
    end
    body[#body + 1] = descriptions(
        compound.item.documentation,
        { scopes = scopes, tparams = templateNames(compound.item) }
    ) .. location(compound.item) .. "</compounddef></doxygen>"
    check(vibe.files.write(output .. "/" .. compound.id .. ".xml", table.concat(body)))
    index[#index + 1] = "<compound refid=\""
        .. compound.id
        .. "\" kind=\""
        .. compound.kind
        .. "\">"
        .. tag("name", compound.name)
    for _, member in ipairs(compound.members) do
        index[#index + 1] = "<member refid=\""
            .. member.id
            .. "\" kind=\""
            .. member.kind
            .. "\">"
            .. tag("name", member.short)
            .. "</member>"
    end
    index[#index + 1] = "</compound>"
end
index[#index + 1] = "</doxygenindex>"
check(vibe.files.write(output .. "/index.xml", table.concat(index)))
vibe.log.info(string.format("Generated %d compounds in %s", #compounds, output))
return true
