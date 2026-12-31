-- Source layout rules based on C++ syntax nodes and physical lines.
local M = {}
-- Declarations that count as members of a class, namespace, or file for the member-spacing rule.
local memberKinds = {
    field_declaration = true,
    function_definition = true,
    template_declaration = true,
    declaration = true,
    alias_declaration = true,
    using_declaration = true,
    enum_specifier = true,
    class_specifier = true,
    struct_specifier = true,
    union_specifier = true,
}

-- 1-based line where node starts or ends.
local function position(node, which)
    local point = which == "start" and node:startPoint() or node:endPoint()
    return point.row + 1
end

local function children(node)
    local items = {}
    for index = 0, node:namedChildCount() - 1 do
        items[#items + 1] = node:namedChild(index)
    end
    return items
end

-- The first non-comment item from index, walking forward (step 1) or backward (step -1).
local function nonComment(items, index, step)
    while index >= 1 and index <= #items do
        if items[index]:type() ~= "comment" then return items[index] end
        index = index + step
    end
end

-- The declarator of the function definition that contains node.
local function functionDeclarator(node)
    local parent = node:parent()
    while parent and parent:type() ~= "function_definition" do
        parent = parent:parent()
    end
    if not parent then return nil end
    for _, child in ipairs(children(parent)) do
        if child:type() == "function_declarator" then return child end
    end
end

-- Return { line, rule, message } findings for one parsed file.
function M.check(source, root, addSpacingFix, addReplacementFix)
    local lines, findings = {}, {}
    local newline = source:find("\r\n", 1, true) and "\r\n" or "\n"
    for line in (source .. "\n"):gmatch("(.-)\n") do
        lines[#lines + 1] = line
    end

    local function blank(line) return line >= 1 and line <= #lines and lines[line]:match("^%s*$") ~= nil end

    -- True when a blank line lies between two nodes.
    local function separated(left, right)
        for line = position(left, "end") + 1, position(right, "start") - 1 do
            if blank(line) then return true end
        end
        return false
    end

    local function add(line, rule, message)
        local finding = { line = line, rule = rule, message = message }
        findings[#findings + 1] = finding
    end

    -- True when only whitespace precedes node on its line.
    local function startsLine(node)
        local point = node:startPoint()
        return lines[point.row + 1]:sub(1, point.column):match("^%s*$") ~= nil
    end

    local function offerSpacingFix(node, rule)
        if addSpacingFix and startsLine(node) then
            local point = node:startPoint()
            addSpacingFix(node:startByte() - point.column, rule)
        end
    end

    local function offerReplacementFix(first, last, text, rule)
        if addReplacementFix then addReplacementFix(first, last, text, rule) end
    end

    -- Rewrite only whitespace around a punctuation token. A comment in the gap makes the edit ambiguous.
    local function initializerFix(punctuation, following, indent, rule)
        local first = punctuation:startByte()
        while first > 0 and source:sub(first, first):match("%s") do
            first = first - 1
        end
        local gap = source:sub(first + 1, following:startByte())
        if gap:match("^%s*" .. punctuation:type():gsub("%p", "%%%0") .. "%s*$") then
            offerReplacementFix(first, following:startByte(), newline .. indent .. punctuation:type() .. " ", rule)
        end
    end

    local function hasFinding(line, rule)
        for _, finding in ipairs(findings) do
            if finding.line == line and finding.rule == rule then return true end
        end
        return false
    end

    -- A member with a standalone comment above it needs a blank line after it.
    local function checkMembers(node)
        local items = children(node)
        for index, item in ipairs(items) do
            if memberKinds[item:type()] then
                local previous = items[index - 1]
                local following = nonComment(items, index + 1, 1)
                if previous and previous:type() == "comment" and following then
                    local commentLine = position(previous, "start")
                    local standalone = lines[commentLine]:sub(1, previous:startPoint().column):match("^%s*$")
                    if
                        standalone
                        and position(previous, "end") + 1 == position(item, "start")
                        and not blank(position(item, "end") + 1)
                    then
                        add(
                            position(item, "end"),
                            "member-spacing",
                            "add a blank line after a member with a preceding comment"
                        )
                        if items[index + 1] == following then offerSpacingFix(following, "member-spacing") end
                    end
                end
            end
        end
    end

    -- A function or lambda body with more than two lines needs a blank line before its final return.
    local function checkFunction(node)
        for _, child in ipairs(children(node)) do
            if child:type() == "compound_statement" then
                local statements = children(child)
                local lastIndex = #statements
                while lastIndex > 0 and statements[lastIndex]:type() == "comment" do
                    lastIndex = lastIndex - 1
                end
                local last = statements[lastIndex]
                local beforeReturn = nonComment(statements, lastIndex - 1, -1)
                local body = child:text(source)
                local bodyLines = 0
                for line in (body:sub(2, -2) .. "\n"):gmatch("(.-)\n") do
                    if line:match("%S") then bodyLines = bodyLines + 1 end
                end
                if
                    bodyLines > 2
                    and beforeReturn
                    and last
                    and last:type() == "return_statement"
                    and not blank(position(last, "start") - 1)
                then
                    add(position(last, "start"), "return-spacing", "add a blank line before the final return")
                    if statements[lastIndex - 1] == beforeReturn then offerSpacingFix(last, "return-spacing") end
                end
                break
            end
        end
    end

    -- A multiline if, or any loop, needs a blank line before the next statement.
    local function checkStatementSpacing(node)
        local items = children(node)
        for index, item in ipairs(items) do
            local kind = item:type()
            local isIf = kind == "if_statement"
            local isLoop = kind == "for_statement" or kind == "for_range_loop" or kind == "while_statement"
            if isIf or isLoop then
                local following = nonComment(items, index + 1, 1)
                -- The comment-spacing rule asks for the blank line above a comment.
                local below = items[index + 1]
                local isCommentBelow = below and below:type() == "comment" and startsLine(below)
                if
                    following
                    and not isCommentBelow
                    and (isLoop or position(item, "start") < position(item, "end"))
                    and position(item, "end") < position(following, "start")
                    and not separated(item, following)
                    and not hasFinding(position(following, "start"), "return-spacing")
                then
                    if isIf then
                        add(
                            position(following, "start"),
                            "if-spacing",
                            "add a blank line after a multiline if statement"
                        )
                        if items[index + 1] == following then offerSpacingFix(following, "if-spacing") end
                    else
                        add(position(following, "start"), "loop-spacing", "add a blank line after a for or while loop")
                        if items[index + 1] == following then offerSpacingFix(following, "loop-spacing") end
                    end
                end
            end
        end
    end

    -- A comment on its own line belongs to what follows, so a blank line separates it from the code above.
    local function checkCommentSpacing(node)
        local items = children(node)
        for index, item in ipairs(items) do
            local previous = items[index - 1]
            if
                item:type() == "comment"
                and startsLine(item)
                and previous
                and previous:type() ~= "comment"
                and position(previous, "end") + 1 == position(item, "start")
            then
                add(position(item, "start"), "comment-spacing", "add a blank line before the comment")
                offerSpacingFix(item, "comment-spacing")
            end
        end
    end

    -- Initializers go on their own lines, starting with ": " or ", " indented four spaces past the declaration.
    local function checkConstructorInitializers(node)
        local declarator = functionDeclarator(node)
        if not declarator then return end

        local colon = node:child(0)
        local first = node:child(1)
        if not colon or not first or colon:type() ~= ":" or first:type() ~= "field_initializer" then return end

        local declarationIndent = #(lines[position(declarator, "start")]:match("^%s*"))
        local indent = string.rep(" ", declarationIndent + 4)
        if
            position(colon, "start") <= position(declarator, "end")
            or not startsLine(colon)
            or colon:startPoint().column ~= declarationIndent + 4
            or position(first, "start") ~= position(colon, "start")
            or first:startPoint().column ~= colon:startPoint().column + 2
        then
            add(
                position(colon, "start"),
                "constructor-colon",
                "put ': ' and the first initializer on a new line, indented by four spaces"
            )
            initializerFix(colon, first, indent, "constructor-colon")
        end

        local previous = first
        for index = 2, node:childCount() - 1 do
            local child = node:child(index)
            if child:type() == "," then
                local nextInitializer = node:child(index + 1)
                if nextInitializer and nextInitializer:type() == "field_initializer" then
                    if
                        position(child, "start") <= position(previous, "end")
                        or not startsLine(child)
                        or child:startPoint().column ~= colon:startPoint().column
                        or position(nextInitializer, "start") ~= position(child, "start")
                        or nextInitializer:startPoint().column ~= child:startPoint().column + 2
                    then
                        add(
                            position(child, "start"),
                            "constructor-comma",
                            "start each later initializer on a new line with ', ' aligned to ':'"
                        )
                        local gap = source:sub(previous:endByte() + 1, nextInitializer:startByte())
                        if gap:match("^%s*,%s*$") then
                            offerReplacementFix(
                                previous:endByte(),
                                nextInitializer:startByte(),
                                newline .. indent .. ", ",
                                "constructor-comma"
                            )
                        end
                    end
                    previous = nextInitializer
                end
            end
        end
    end

    -- Class members are private by default, so a leading private: is redundant.
    local function checkClassAccess(node)
        for _, body in ipairs(children(node)) do
            if body:type() == "field_declaration_list" then
                local implicitPrivate = true
                local members = children(body)
                for index, member in ipairs(members) do
                    if member:type() == "access_specifier" then
                        if member:text(source) == "private" and implicitPrivate then
                            add(
                                position(member, "start"),
                                "implicit-private",
                                "remove 'private:' before the first public or protected section"
                            )
                            local row = member:startPoint().row + 1
                            local previous = members[index - 1]
                            local attachedComment = previous
                                and previous:type() == "comment"
                                and position(previous, "end") + 1 == row
                            if lines[row]:match("^%s*private:%s*$") and not attachedComment then
                                local lineStart = member:startByte() - member:startPoint().column
                                local lineEnd = source:find("\n", member:endByte() + 1, true) or #source
                                offerReplacementFix(lineStart, lineEnd, "", "implicit-private")
                            end
                        else
                            implicitPrivate = false
                        end
                    end
                end
                break
            end
        end
    end

    -- Walk the tree and apply each rule to the node kinds it covers.
    local function visit(node)
        local kind = node:type()
        if kind == "translation_unit" or kind == "declaration_list" or kind == "field_declaration_list" then
            checkMembers(node)
        end
        if kind == "function_definition" or kind == "lambda_expression" then checkFunction(node) end
        if kind == "class_specifier" then checkClassAccess(node) end
        if kind == "field_initializer_list" then checkConstructorInitializers(node) end
        if kind == "compound_statement" then
            checkStatementSpacing(node)
            checkCommentSpacing(node)
        end
        for _, child in ipairs(children(node)) do
            visit(child)
        end
    end

    visit(root)
    table.sort(findings, function(a, b)
        if a.line ~= b.line then return a.line < b.line end
        return a.rule < b.rule
    end)
    return findings
end

return M
