-- Suggest std::format for string concatenation chains: three or more operands joined by `+`,
-- at least one of them recognizably a std::string or a string literal. Also suggest it for a local
-- string stream that is only written with `<<` and then read with `.str()`.
local M = {}

M.min_operands = 3

-- Calls whose result is a std::string.
local stringFunctions = { ["std::string"] = true, ["std::to_string"] = true, ["std::format"] = true }
local stringMethods = { string = true, generic_string = true, str = true, substr = true }
local stringTypes = { ["std::string"] = true, string = true }
local streamTypes = {
    ["std::ostringstream"] = true,
    ["std::stringstream"] = true,
    ["std::wostringstream"] = true,
    ["std::wstringstream"] = true,
    ostringstream = true,
    stringstream = true,
}

-- Named children other than comments, which can appear anywhere inside an expression.
local function parts(node)
    local list = {}
    for index = 0, node:namedChildCount() - 1 do
        local child = node:namedChild(index)
        if child:type() ~= "comment" then list[#list + 1] = child end
    end
    return list
end

-- True for a binary expression whose operator is +.
local function isPlus(node)
    if node:type() ~= "binary_expression" then return false end
    for index = 0, node:childCount() - 1 do
        local child = node:child(index)
        if not child:isNamed() then return child:type() == "+" end
    end
    return false
end

-- Flatten a chain of + into its operands, left to right.
local function operands(node, list)
    if isPlus(node) then
        local left, right = table.unpack(parts(node))
        operands(left, list)
        operands(right, list)
    else
        list[#list + 1] = node
    end
    return list
end

-- True when two node handles refer to the same syntax node.
local function same(a, b) return a ~= nil and b ~= nil and a:startByte() == b:startByte() and a:endByte() == b:endByte() end

-- True for a binary expression whose operator is <<.
local function isShift(node)
    if node:type() ~= "binary_expression" then return false end
    for index = 0, node:childCount() - 1 do
        local child = node:child(index)
        if not child:isNamed() then return child:type() == "<<" end
    end
    return false
end

-- Identifiers named `name` inside `node`, in source order.
local function identifiersNamed(node, name, source, list)
    if node:type() == "identifier" and node:text(source) == name then list[#list + 1] = node end
    for index = 0, node:namedChildCount() - 1 do
        identifiersNamed(node:namedChild(index), name, source, list)
    end
    return list
end

-- How a stream variable is used: "write" as the leftmost operand of a discarded `<<` chain,
-- "read" as `name.str()` without arguments, or nil for anything else.
local function streamUse(identifier, source)
    local parent = identifier:parent()
    if parent and isShift(parent) and same(parts(parent)[1], identifier) then
        local chain = parent
        while chain:parent() and isShift(chain:parent()) and same(parts(chain:parent())[1], chain) do
            chain = chain:parent()
        end
        if not (chain:parent() and chain:parent():type() == "expression_statement") then return nil end
        -- Copying a stream buffer, as in `buffer << file.rdbuf()`, has no std::format equivalent.
        if chain:text(source):find("rdbuf%s*%(") then return nil end
        return "write"
    end
    if parent and parent:type() == "field_expression" and same(parts(parent)[1], identifier) then
        local pieces = parts(parent)
        local call = parent:parent()
        if pieces[#pieces]:text(source) == "str" and call and call:type() == "call_expression" then
            local arguments = parts(call)[2]
            if arguments and #parts(arguments) == 0 then return "read" end
        end
    end
    return nil
end

-- Findings for local string streams that only build a string: written with << and read with .str().
local function streamFindings(source, root, project)
    local findings = {}
    local matches = root:query("(declaration type: (_) @type declarator: (identifier) @name) @declaration")
    for _, match in ipairs(matches:has_value() and matches:value() or {}) do
        local block = match.declaration:parent()
        if streamTypes[match.type:text(source)] and block and block:type() == "compound_statement" then
            local name = match.name:text(source)
            local uses = { write = 0, read = 0 }
            local onlyBuilds = true
            for _, identifier in ipairs(identifiersNamed(block, name, source, {})) do
                if identifier:startByte() > match.name:startByte() then
                    local declaration = project:declarationOf(identifier)
                    if
                        not declaration
                        or not declaration.node
                        or declaration.node:startByte() ~= match.declaration:startByte()
                    then
                        goto continueStreamUse
                    end
                    local use = streamUse(identifier, source)
                    if not use then
                        onlyBuilds = false
                        break
                    end
                    uses[use] = uses[use] + 1
                end
                ::continueStreamUse::
            end
            if onlyBuilds and uses.write > 0 and uses.read > 0 then
                findings[#findings + 1] = {
                    line = match.declaration:startPoint().row + 1,
                    rule = "string-format",
                    message = ("%s only builds a string with <<; use std::format"):format(match.type:text(source)),
                }
            end
        end
    end
    return findings
end

-- Return { line, rule, message } findings for one parsed file.
function M.check(source, root, project)
    assert(project, "string-format needs a Project for type and declaration lookup")
    local findings = {}

    -- True when an operand is recognizably a string.
    local function isString(node)
        local kind = node:type()
        if kind == "string_literal" or kind == "raw_string_literal" or kind == "concatenated_string" then
            return true
        end
        if kind == "parenthesized_expression" then
            local inner = parts(node)[1]
            return inner ~= nil and isString(inner)
        end
        if kind == "conditional_expression" then
            -- The condition comes first; either branch can make the result a string.
            local branches = parts(node)
            for index = 2, #branches do
                if isString(branches[index]) then return true end
            end
            return false
        end
        if kind == "call_expression" then
            local callee = parts(node)[1]
            if not callee then return false end
            if stringFunctions[callee:text(source)] then return true end
            if callee:type() == "field_expression" then
                local pieces = parts(callee)
                local field = pieces[#pieces]
                return field ~= nil and stringMethods[field:text(source)] == true
            end
            return false
        end
        if kind == "identifier" then
            local t = project:typeOf(node)
            return t ~= nil and t.pointers == 0 and stringTypes[t.name] == true
        end
        return false
    end

    -- Report each outermost + chain once.
    local function visit(node)
        local parent = node:parent()
        if isPlus(node) and not (parent and isPlus(parent)) then
            local list = operands(node, {})
            if #list >= M.min_operands then
                for _, operand in ipairs(list) do
                    if isString(operand) then
                        findings[#findings + 1] = {
                            line = node:startPoint().row + 1,
                            rule = "string-format",
                            message = ("%d values concatenated with +; use std::format"):format(#list),
                        }
                        break
                    end
                end
            end
        end
        for index = 0, node:namedChildCount() - 1 do
            visit(node:namedChild(index))
        end
    end

    visit(root)
    for _, finding in ipairs(streamFindings(source, root, project)) do
        findings[#findings + 1] = finding
    end
    return findings
end

return M
