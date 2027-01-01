-- Find optional and expected values tested directly as an if condition.
local M = {}

local query = "(if_statement condition: (condition_clause value: (_) @value) @clause) @statement"
local directMember = {
    identifier = true,
    qualified_identifier = true,
    field_expression = true,
    call_expression = true,
    subscript_expression = true,
    parenthesized_expression = true,
}

local function memberReceiver(node, source)
    local text = node:text(source)
    return directMember[node:type()] and text or "(" .. text .. ")"
end

function M.check(project, file)
    local source = project:source(file)
    local findings = {}
    for _, match in ipairs(project:query(file, query)) do
        local value = match.value:unparen()
        local negated = false
        if value:type() == "unary_expression" then
            local operator = value:operator(source)
            if operator == "!" or operator == "not" then
                negated = true
                value = value:childByFieldName("argument"):unparen()
            end
        end

        local valueType = project:typeOf(value)
        if
            valueType
            and valueType.pointers == 0
            and (valueType:is("std::optional") or valueType:is("std::expected"))
        then
            local test = memberReceiver(value, source) .. ".has_value()"
            if negated then test = "not " .. test end
            local replacement = test

            local initializer = match.clause:childByFieldName("initializer")
            if initializer then test = initializer:text(source) .. " " .. test end
            local prefix = match.statement:text(source):match("^if%s+constexpr") and "if constexpr" or "if"
            local point = match.value:startPoint()
            findings[#findings + 1] = {
                file = file,
                line = point.row + 1,
                column = point.column + 1,
                endLine = match.value:endPoint().row + 1,
                endColumn = match.value:endPoint().column + 1,
                expression = value:text(source),
                suggestion = prefix .. " (" .. test .. ")",
                startByte = match.value:startByte(),
                endByte = match.value:endByte(),
                replacement = replacement,
            }
        end
    end
    return findings
end

return M
