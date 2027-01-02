-- Find `char const*` parameters of functions and lambdas, where std::string_view keeps the length and takes any string.
-- Allowed are parameters whose type something else decides: extern "C" functions, C variadic functions, literal
-- operators, and overloads that stand beside one with std::string_view.
local M = { name = "prefer-string-view", scope = "file", tree = true }

local scopes = { translation_unit = true, declaration_list = true, field_declaration_list = true }
local parameterKinds = { parameter_declaration = true, optional_parameter_declaration = true }

-- One pointer to const char: not a pointer to a pointer, a reference to a pointer, or an array of pointers.
local function isText(parameter, source)
    if parameter:childByFieldName("type"):text(source) ~= "char" then return false end
    local inner = parameter:childByFieldName("declarator"):childByFieldName("declarator")
    if inner and inner:type() ~= "identifier" then return false end
    for _, child in ipairs(parameter:namedChildren()) do
        if child:type() == "type_qualifier" and child:text(source) == "const" then return true end
    end
    return false
end

-- The name of the function that owns a parameter list; "" for a lambda, nil for the type of a function pointer.
local function ownerName(list, source)
    local owner = list:parent()
    if owner:type() == "lambda_declarator" then return "" end
    if owner:type() ~= "function_declarator" then return nil end
    local name = owner:childByFieldName("declarator")
    return name:type() ~= "parenthesized_declarator" and name:text(source) or nil
end

local function isVariadic(list)
    for _, child in ipairs(list:children()) do
        if child:type() == "..." then return true end
    end
    return false
end

local function hasCLinkage(node, source)
    while node do
        if node:type() == "linkage_specification" then return node:childByFieldName("value"):text(source) == "\"C\"" end
        node = node:parent()
    end
    return false
end

local function parametersOf(list)
    local parameters = {}
    for _, child in ipairs(list:namedChildren()) do
        if parameterKinds[child:type()] then parameters[#parameters + 1] = child end
    end
    return parameters
end

-- The same for a parameter and its counterparts: those at its position in functions of the same class, namespace,
-- or file with the same name and number of parameters.
local function positionKey(list, name, count, index)
    local scope = list:parent()
    while scope:parent() and not scopes[scope:type()] do
        scope = scope:parent()
    end
    return ("%d:%d:%s:%d:%d"):format(scope:startByte(), scope:endByte(), name:gsub("%s", ""), count, index)
end

-- The positions at which some function takes a std::string_view.
local function viewPositions(root, source)
    local positions = {}
    for _, match in ipairs(root:query("(function_declarator parameters: (parameter_list) @list)"):value()) do
        local name = ownerName(match.list, source)
        local parameters = name and parametersOf(match.list) or {}
        for index, parameter in ipairs(parameters) do
            if parameter:childByFieldName("type"):text(source):find("string_view", 1, true) then
                positions[positionKey(match.list, name, #parameters, index)] = true
            end
        end
    end
    return positions
end

local function hasViewOverload(parameter, name, positions)
    local list = parameter:parent()
    local parameters = parametersOf(list)
    for index, candidate in ipairs(parameters) do
        if candidate:startByte() == parameter:startByte() then
            return positions[positionKey(list, name, #parameters, index)] == true
        end
    end
    return false
end

local pointers = [[(parameter_list (_ type: (primitive_type)
    declarator: [(pointer_declarator) (abstract_pointer_declarator)]) @parameter)]]

local function check(project, file, findings)
    local source = project:source(file)
    local root = project:tree(file):rootNode()
    local positions
    for _, match in ipairs(root:query(pointers):value()) do
        local parameter = match.parameter
        local list = parameter:parent()
        local name = isText(parameter, source) and ownerName(list, source)
        if name and not name:match("^operator%s*\"\"") and not isVariadic(list) and not hasCLinkage(list, source) then
            positions = positions or viewPositions(root, source)
            if not hasViewOverload(parameter, name, positions) then
                local point = parameter:startPoint()
                findings[#findings + 1] = {
                    file = file,
                    line = point.row + 1,
                    column = point.column + 1,
                    endLine = parameter:endPoint().row + 1,
                    endColumn = parameter:endPoint().column + 1,
                    rule = M.name,
                    message = "take a std::string_view instead of char const*",
                }
            end
        end
    end
end

function M.run(env)
    local findings = {}
    for _, file in ipairs(env.targets) do
        check(env.project, file, findings)
    end
    return findings
end

return M
