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

-- Longest line that an enumerator comment may make, as in .clang-format.
local columnLimit = 120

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

-- The text of a documentation block that only holds a one-line summary, or nil.
local function summaryOf(comment)
    local inner = comment:match("^/%*%*([^*<].*)%*/$")
    if not inner then return nil end

    local text
    for line in (inner .. "\n"):gmatch("(.-)\n") do
        local content = line:gsub("^%s*%*?%s*", ""):gsub("%s*$", "")
        if content ~= "" then
            if text then return nil end
            text = content
        end
    end
    text = text and text:gsub("^[@\\]brief%s+", "")
    -- Any other command, such as @deprecated or @{, needs its block.
    if not text or text:find("^[@\\]") then return nil end

    return text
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
        return finding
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

    -- False when the caller cannot take the fix now.
    local function offerReplacementFix(first, last, text, rule)
        return not addReplacementFix or addReplacementFix(first, last, text, rule) ~= false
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
                        -- The comment of the next member moves down with it; one behind this member stays.
                        local below = items[index + 1]
                        if not startsLine(below) then below = items[index + 2] end
                        if below and not below:text(source):match("^//[/!]<") then
                            offerSpacingFix(below, "member-spacing")
                        end
                    end
                end
            end
        end
    end

    -- Merge edits, which must not overlap, into one replacement for the finding.
    local function offerEdits(edits, finding)
        table.sort(edits, function(left, right) return left.first < right.first end)
        local parts, written = {}, edits[1].first
        for _, edit in ipairs(edits) do
            parts[#parts + 1] = source:sub(written + 1, edit.first) .. edit.text
            written = edit.last
        end
        if not offerReplacementFix(edits[1].first, written, table.concat(parts), finding.rule) then
            finding.message = finding.message .. " (fix their doc-style findings first)"
        end
    end

    local function lineStart(node) return node:startByte() - node:startPoint().column end

    -- The byte after the last character of the line on which node starts.
    local function lineEnd(node) return lineStart(node) + #lines[position(node, "start")]:gsub("\r$", "") end

    -- The ///< comments behind the enumerator at index, including the lines that continue the first.
    local function trailingComments(items, index)
        local found = {}
        local row = position(items[index], "end")
        for next = index + 1, #items do
            local item = items[next]
            if
                item:type() ~= "comment"
                or position(item, "start") ~= row
                or item:text(source):sub(1, 4) ~= "///<"
                or (#found > 0 and not startsLine(item))
            then
                break
            end
            found[#found + 1] = item
            row = row + 1
        end

        return found
    end

    -- The text of ///< comments as one line, or nil when a later line starts a command or a paragraph.
    local function trailingSummary(comments)
        local parts = {}
        for index, comment in ipairs(comments) do
            local text = comment:text(source):sub(5):gsub("^%s+", ""):gsub("%s+$", "")
            if index == 1 then text = text:gsub("^[@\\]brief%s+", "") end
            if text == "" or (index > 1 and text:find("^[@\\]")) then return nil end
            parts[index] = text
        end

        return table.concat(parts, " ")
    end

    -- The documented enumerators, and whether their comments can be moved.
    local function documentedEnumerators(items)
        local entries, movable = {}, true
        for index, item in ipairs(items) do
            local kind = item:type()
            if kind == "enumerator" then
                local previous = items[index - 1]
                local above = previous
                    and previous:type() == "comment"
                    and startsLine(previous)
                    and position(previous, "end") + 1 == position(item, "start")
                    and previous:text(source):find("^/[%*/][%*!/]")
                    and not previous:text(source):find("^///<")
                    and previous
                local trailing = trailingComments(items, index)
                if above or trailing[1] then
                    local codeEnd = trailing[1] and trailing[1]:startByte() or lineEnd(item)
                    local code = source:sub(item:startByte() + 1, codeEnd):gsub("%s*$", "")
                    movable = movable
                        and startsLine(item)
                        and position(item, "start") == position(item, "end")
                        and code:sub(item:endByte() - item:startByte() + 1):match("^%s*,?$")
                        and not (above and trailing[1])
                        and not (above and above:text(source):sub(1, 3) ~= "/**")
                    entries[#entries + 1] = {
                        item = item,
                        above = above,
                        trailing = trailing,
                        hasNext = nonComment(items, index + 1, 1) ~= nil,
                        codeEnd = item:startByte() + #code,
                        summary = trailing[1] and trailingSummary(trailing) or above and summaryOf(above:text(source)),
                    }
                    movable = movable and not (trailing[1] and not entries[#entries].summary)
                end
            elseif kind ~= "comment" then
                movable = false
            end
        end

        return entries, movable
    end

    -- Edits that put every comment behind its enumerator, or nil when one does not fit there.
    local function editsForBehind(entries)
        local width = 0
        for _, entry in ipairs(entries) do
            width = math.max(width, entry.codeEnd - lineStart(entry.item))
        end

        -- The first byte of each blank line to remove, by row.
        local edits, blanks = {}, {}
        for _, entry in ipairs(entries) do
            if not entry.summary or width + #"  ///< " + #entry.summary > columnLimit then return nil end

            local padding = string.rep(" ", width - (entry.codeEnd - lineStart(entry.item)))
            local last = entry.trailing[1] and lineEnd(entry.trailing[#entry.trailing]) or lineEnd(entry.item)
            edits[#edits + 1] = { first = entry.codeEnd, last = last, text = padding .. "  ///< " .. entry.summary }
            if entry.above then
                -- Blank lines around the enumerator only set its comment apart, so they go too.
                local first = lineStart(entry.above)
                local row = position(entry.above, "start") - 1
                while blank(row) do
                    first = first - #lines[row] - 1
                    blanks[row] = first
                    row = row - 1
                end
                local below = lineStart(entry.item)
                row = position(entry.item, "start")
                while entry.hasNext and blank(row + 1) do
                    below = below + #lines[row] + 1
                    row = row + 1
                    blanks[row] = below
                end
                edits[#edits + 1] = { first = lineStart(entry.above), last = lineStart(entry.item), text = "" }
            end
        end

        for row, first in pairs(blanks) do
            edits[#edits + 1] = { first = first, last = first + #lines[row] + 1, text = "" }
        end

        return edits
    end

    -- A documentation block with the summary, wrapped at the column limit.
    local function blockOf(summary, indent)
        local text = summary:find("^[@\\]") and summary or "@brief " .. summary
        local rows = { indent .. " *" }
        for word in text:gmatch("%S+") do
            if #rows[#rows] + 1 + #word > columnLimit then rows[#rows + 1] = indent .. " *" end
            rows[#rows] = rows[#rows] .. " " .. word
        end

        return indent .. "/**" .. newline .. table.concat(rows, newline) .. newline .. indent .. " */" .. newline
    end

    -- Edits that put every comment above its enumerator, with a blank line after each.
    local function editsForAbove(entries)
        local edits = {}
        for _, entry in ipairs(entries) do
            local item = entry.item
            local last = entry.trailing[#entry.trailing]
            if last then
                local indent = source:sub(lineStart(item) + 1, item:startByte())
                local text = blockOf(entry.summary, indent)
                edits[#edits + 1] = { first = lineStart(item), last = lineStart(item), text = text }
            end
            local gap = entry.hasNext and not blank(position(last or item, "start") + 1) and newline or ""
            if last or gap ~= "" then
                edits[#edits + 1] =
                    { first = last and entry.codeEnd or lineEnd(item), last = lineEnd(last or item), text = gap }
            end
        end

        return edits
    end

    -- Each enumerator with a comment above it needs a blank line after it.
    local function checkEnumeratorSpacing(items)
        for index, item in ipairs(items) do
            local previous = items[index - 1]
            local following = nonComment(items, index + 1, 1)
            if
                item:type() == "enumerator"
                and previous
                and previous:type() == "comment"
                and startsLine(previous)
                and position(previous, "end") + 1 == position(item, "start")
                and following
                and following:type() == "enumerator"
                and position(item, "end") < position(following, "start")
                and not blank(position(item, "end") + 1)
            then
                add(
                    position(item, "end"),
                    "member-spacing",
                    "add a blank line after an enumerator with a preceding comment"
                )
                local below = items[index + 1]
                if startsLine(below) then offerSpacingFix(below, "member-spacing") end
            end
        end
    end

    -- All comments of an enumeration go behind its enumerators when every one fits there, and above them otherwise.
    local function checkEnumerators(node)
        local items = children(node)
        local entries, movable = documentedEnumerators(items)
        local above, behind, fits = nil, nil, true
        for _, entry in ipairs(entries) do
            above = above or entry.above
            behind = behind or entry.trailing[1]
            fits = fits and #entry.trailing == 1 and lineEnd(entry.item) - lineStart(entry.item) <= columnLimit
        end
        if behind and not above and fits then return end

        local edits = movable and entries[1] and editsForBehind(entries)
        local line = entries[1] and position(entries[1].above or entries[1].item, "start")
        if edits then
            local finding = add(
                line,
                "enumerator-comment",
                "put the comments of this enumeration behind its enumerators with ///<; all of them fit"
            )
            offerEdits(edits, finding)
        elseif behind and (above or movable) then
            local finding = add(
                line,
                "enumerator-comment",
                "put the comments of this enumeration above its enumerators; not all of them fit behind"
            )
            if movable then offerEdits(editsForAbove(entries), finding) end
        else
            checkEnumeratorSpacing(items)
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
        if kind == "enumerator_list" then checkEnumerators(node) end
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
