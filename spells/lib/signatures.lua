-- One-line C++ declarations for context items, as shown by llm-doc and project-browser.
local names = dofile(vibe.spellDir .. "/lib/names.lua")
local M = {}

local function trim(text) return ((text or ""):gsub("^%s+", ""):gsub("%s+$", "")) end

-- Collapse whitespace, including line breaks, to single spaces.
function M.one_line(text) return trim((text or ""):gsub("[%s\t\r\n]+", " ")) end

-- "template<...> " for a declaration, or "" when it has no template parameters.
function M.template_prefix(params)
    if not params or #params == 0 then return "" end
    local list = {}
    for _, param in ipairs(params) do
        local kind = param.type and param.type ~= "" and param.type or param.kind or "typename"
        if kind == "type" then kind = "typename" end
        local name = param.name ~= "" and param.name or "_"
        list[#list + 1] = trim(kind .. " " .. name .. (param.isPack and "..." or ""))
    end
    return "template<" .. table.concat(list, ", ") .. "> "
end

-- One-line signature of a function, or of a member function when member is true.
function M.callable(item, member)
    local args = {}
    for _, param in ipairs(item.parameters or {}) do
        args[#args + 1] = trim((param.type or "") .. " " .. (param.name or ""))
    end
    if item.isVariadic then args[#args + 1] = "..." end
    local head = M.template_prefix(item.templateParameters)
    if not item.isConstructor and not item.isDestructor and item.returnType ~= "" then
        head = head .. item.returnType .. " "
    end
    head = head .. names.short(item.name) .. "(" .. table.concat(args, ", ") .. ")"
    if member then
        if item.isConst then head = head .. " const" end
        if item.isVolatile then head = head .. " volatile" end
        if item.refQualifier ~= "" then head = head .. " " .. item.refQualifier end
    end
    if item.exceptionSpecification ~= "" then head = head .. " " .. item.exceptionSpecification end
    for _, clause in ipairs(item.requiresClauses or {}) do
        head = head .. " " .. clause
    end
    if item.isPureVirtual then head = head .. " = 0" end
    if item.isDefaulted then head = head .. " = default" end
    if item.isDeleted then head = head .. " = delete" end
    return M.one_line(head)
end

-- One-line declaration of any entity kind. relative, when given, spells file names.
function M.signature(kind, item, relative)
    local name = names.short(item.name or "")
    if kind == "function" or kind == "method" then return M.callable(item, kind == "method") end
    if kind == "class" or kind == "struct" or kind == "union" then
        local bases = {}
        for _, base in ipairs(item.bases or {}) do
            bases[#bases + 1] =
                trim((base.access or "") .. " " .. (base.isVirtual and "virtual " or "") .. (base.type or ""))
        end
        local constraints = ""
        for _, clause in ipairs(item.requiresClauses or {}) do
            constraints = constraints .. clause .. " "
        end
        return M.template_prefix(item.templateParameters)
            .. constraints
            .. kind
            .. " "
            .. name
            .. (#bases > 0 and " : " .. table.concat(bases, ", ") or "")
    end
    if kind == "concept" then
        return M.template_prefix(item.templateParameters) .. "concept " .. name .. " = " .. item.constraint
    end
    if kind == "enum" then
        return "enum "
            .. (item.isScoped and "class " or "")
            .. name
            .. (item.underlyingType ~= "" and " : " .. item.underlyingType or "")
    end
    if kind == "alias" then
        return M.template_prefix(item.templateParameters)
            .. (
                item.isTypedef and "typedef " .. item.targetType .. " " .. name
                or "using " .. name .. " = " .. item.targetType
            )
    end
    if kind == "variable" then
        local initializer = item.initializer or ""
        if #initializer > 160 or initializer:find("\n", 1, true) then
            initializer = "<initializer omitted; see source>"
        end
        return (item.isStatic and "static " or "")
            .. (item.isConstexpr and "constexpr " or "")
            .. item.type
            .. " "
            .. name
            .. (item.bitWidth ~= "" and " : " .. item.bitWidth or "")
            .. (initializer ~= "" and " = " .. initializer or "")
    end
    if kind == "macro" then
        local args = item.isFunctionLike and "(" .. table.concat(item.parameters or {}, ", ") .. ")" or ""
        local replacement = item.replacement or ""
        if #replacement > 240 then replacement = "<replacement omitted; see source>" end
        return "#define " .. name .. args .. " " .. replacement
    end
    if kind == "file" then return "file " .. (relative and relative(item.name) or item.name) end
    if kind == "module" then return "module " .. item.name end
    return kind .. " " .. name
end

return M
