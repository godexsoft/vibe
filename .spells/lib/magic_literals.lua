-- Find string and numeric literals that deserve a named constant.
local M = {}

local literalKinds = {
    number_literal = "number",
    string_literal = "string",
    raw_string_literal = "string",
}

-- Lowercase standard types that wrap a literal, as in `std::string_view("text")` or `std::chrono::seconds(5)`.
local stdTypes = {
    string = true,
    string_view = true,
    wstring = true,
    wstring_view = true,
    u8string = true,
    u8string_view = true,
    path = true,
    regex = true,
    byte = true,
    size_t = true,
    ptrdiff_t = true,
    nanoseconds = true,
    microseconds = true,
    milliseconds = true,
    seconds = true,
    minutes = true,
    hours = true,
    days = true,
}

-- Whether the callee names a type, so the call converts its argument like `Type{...}` does. Without semantic
-- lookup this relies on naming: PascalCase project types, ALL_CAPS macros excluded, and known std types.
local function namesType(callee, source)
    local kind = callee:type()
    if kind == "primitive_type" or kind == "template_type" or kind == "sized_type_specifier" then return true end
    local name = callee:text(source):match("([%w_]+)%s*$") or ""
    if name:match("^%u") and name:match("%l") then return true end
    return stdTypes[name] == true or name:match("^u?int%d+_t$") ~= nil
end

local function transparentCall(call, source)
    local callee = call:childByFieldName("function")
    if not callee then return false end
    local name = callee:text(source)
    return name:match("^static_cast%s*<") ~= nil
        or name:match("^reinterpret_cast%s*<") ~= nil
        or name:match("^const_cast%s*<") ~= nil
        or name:match("^dynamic_cast%s*<") ~= nil
        or namesType(callee, source)
end

-- A named constant already gives direct initializer literals a meaning.
local function namedConstant(node, source)
    local current = node:parent()
    local insideCall = false
    while current do
        local kind = current:type()
        if kind == "call_expression" and not transparentCall(current, source) then insideCall = true end
        if kind == "init_declarator" then
            local declarator = current:childByFieldName("declarator")
            local name = declarator and declarator:text(source) or ""
            if insideCall then return false end
            if name:match("%f[%w_]k[%u_][%w_]*%f[^%w_]") then return true end
            local declaration = current:parent()
            if declaration then
                local prefix = source:sub(declaration:startByte() + 1, current:startByte())
                return prefix:match("%f[%w_]constexpr%f[^%w_]") ~= nil or prefix:match("%f[%w_]const%f[^%w_]") ~= nil
            end
            return false
        end
        if kind == "field_declaration" then
            if insideCall then return false end
            local prefix = source:sub(current:startByte() + 1, node:startByte())
            return prefix:match("%f[%w_]constexpr%f[^%w_]") ~= nil
                and prefix:match("%f[%w_]k[%u_][%w_]*%f[^%w_]") ~= nil
        end
        if kind == "function_definition" or kind == "compound_statement" then break end
        current = current:parent()
    end
    return false
end

local function inInclude(node)
    local current = node:parent()
    while current do
        if current:type() == "preproc_include" then return true end
        current = current:parent()
    end
    return false
end

local function inEnumerator(node)
    local current = node:parent()
    while current do
        if current:type() == "enumerator" then return true end
        current = current:parent()
    end
    return false
end

local function requiredLiteral(node)
    local parent = node:parent()
    if parent and parent:type() == "linkage_specification" then return true end
    local current = node:parent()
    while current do
        local kind = current:type()
        if kind == "attribute_specifier" then return true end
        if kind == "function_definition" or kind == "translation_unit" then break end
        current = current:parent()
    end
    return false
end

local function ignoredNumber(node, source)
    local text = node:text(source):gsub("'", "")
    text = text:gsub("^[+%-]", "")
    local integer = text:gsub("[uUlLzZ]+$", "")
    local value
    if integer:match("^0[xX][%da-fA-F]+$") then
        value = tonumber(integer:sub(3), 16)
    elseif integer:match("^0[bB][01]+$") then
        value = tonumber(integer:sub(3), 2)
    elseif integer:match("^0[0-7]+$") then
        value = tonumber(integer, 8)
    elseif integer:match("^%d+$") then
        value = tonumber(integer)
    end
    if value then return value <= 4 end

    local floating = text:gsub("[fFlL]$", "")
    if floating:find("[%.eEpP]") then
        value = tonumber(floating)
        return value == 0 or value == 1 or value == 100
    end
    return false
end

local function bitfieldWidth(node)
    local current = node:parent()
    while current do
        if current:type() == "bitfield_clause" then return true end
        if current:type() == "field_declaration" then break end
        current = current:parent()
    end
    return false
end

local function simpleString(text)
    return text:match("^[LuU8]*\"\"$") ~= nil
        or text:match("^R\"[%w_]*%(%)[%w_]*\"$") ~= nil
        or text:match("^[LuU8]*\"{}\"$") ~= nil
end

local formatArgumentIndex = {
    ["std::format"] = 1,
    ["std::format_to"] = 2,
    ["std::format_to_n"] = 3,
    ["std::formatted_size"] = 1,
    ["std::vformat"] = 1,
    ["std::vformat_to"] = 2,
}

local function isFormatArgument(node, source)
    local current = node
    local parent = current:parent()
    while parent and parent:type() == "parenthesized_expression" do
        current, parent = parent, parent:parent()
    end
    if not parent or parent:type() ~= "argument_list" then return false end
    local call = parent:parent()
    if not call or call:type() ~= "call_expression" then return false end
    local callee = call:childByFieldName("function")
    local name = callee and callee:text(source):gsub("^::", "") or ""
    local index = formatArgumentIndex[name]
    return index ~= nil and parent:namedChild(index - 1) == current
end

-- GoogleTest assertions and the macros whose streamed messages explain a failure.
local function assertionMacro(name)
    return name:match("^EXPECT_[%u_]+$") ~= nil
        or name:match("^ASSERT_[%u_]+$") ~= nil
        or name == "FAIL"
        or name == "ADD_FAILURE"
        or name == "GTEST_SKIP"
        or name == "SUCCEED"
end

local function assertionCall(node, source)
    if node:type() ~= "call_expression" then return false end
    local callee = node:childByFieldName("function")
    return callee ~= nil and callee:type() == "identifier" and assertionMacro(callee:text(source))
end

-- The leftmost operand of a `<<` chain, which is the assertion when the chain streams a failure message.
local function streamHead(node, source)
    while node and node:type() == "binary_expression" do
        local operator = node:childByFieldName("operator")
        if not operator or operator:text(source) ~= "<<" then break end
        node = node:childByFieldName("left")
    end
    return node
end

-- An expected value or failure message states what the test checks, so naming it adds nothing.
local function inAssertion(node, source)
    local current = node:parent()
    while current do
        local kind = current:type()
        if assertionCall(current, source) then return true end
        if kind == "binary_expression" then
            local head = streamHead(current, source)
            if head and assertionCall(head, source) then return true end
        end
        if kind == "function_definition" or kind == "lambda_expression" or kind == "translation_unit" then break end
        current = current:parent()
    end
    return false
end

-- A raw string that spans lines embeds a source or document; its contents are data, not a magic value.
local function embeddedDocument(node, source)
    return node:type() == "raw_string_literal" and node:text(source):find("\n", 1, true) ~= nil
end

-- Return { line, column, rule, message } findings for one parsed C++ file.
function M.check(source, root)
    local findings = {}
    local function visit(node)
        local kind = node:type()
        local literal = literalKinds[kind]
        if literal then
            local value = node:text(source)
            local parent = node:parent()
            local concatenated = parent and parent:type() == "concatenated_string"
            if
                not concatenated
                and not requiredLiteral(node)
                and not namedConstant(node, source)
                and not inInclude(node)
                and not inEnumerator(node)
                and not inAssertion(node, source)
                and not embeddedDocument(node, source)
            then
                local simple = (literal == "string" and (simpleString(value) or isFormatArgument(node, source)))
                    or (literal == "number" and (ignoredNumber(node, source) or bitfieldWidth(node)))
                if not simple then
                    local point = node:startPoint()
                    findings[#findings + 1] = {
                        line = point.row + 1,
                        column = point.column + 1,
                        endLine = node:endPoint().row + 1,
                        endColumn = node:endPoint().column + 1,
                        rule = "magic-" .. literal,
                        message = ("replace %s with a named kConstant"):format(value:sub(1, 60)),
                    }
                end
            end
        elseif kind == "concatenated_string" then
            if
                not namedConstant(node, source)
                and not inInclude(node)
                and not inEnumerator(node)
                and not inAssertion(node, source)
                and not isFormatArgument(node, source)
            then
                local point = node:startPoint()
                findings[#findings + 1] = {
                    line = point.row + 1,
                    column = point.column + 1,
                    endLine = node:endPoint().row + 1,
                    endColumn = node:endPoint().column + 1,
                    rule = "magic-string",
                    message = "replace concatenated string with a named kConstant",
                }
            end
        end
        for index = 0, node:namedChildCount() - 1 do
            visit(node:namedChild(index))
        end
    end
    visit(root)
    return findings
end

return M
