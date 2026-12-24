-- Source-level doc comment style checks. Kept separate from the spell for fixture testing.
local M = {}
-- Doxygen commands that must be spelled with @ rather than a backslash.
local commands = {
    "brief",
    "param",
    "tparam",
    "return",
    "returns",
    "retval",
    "note",
    "warning",
    "pre",
    "post",
    "see",
    "sa",
    "ref",
    "throw",
    "throws",
    "exception",
    "deprecated",
    "details",
    "code",
    "endcode",
    "verbatim",
    "endverbatim",
    "li",
    "arg",
    "c",
    "internal",
    "since",
    "todo",
    "attention",
    "remark",
    "remarks",
    "ingroup",
    "defgroup",
}
-- Tags that start a paragraph and are checked for extra indentation.
local blockTags = {
    "param",
    "tparam",
    "return",
    "returns",
    "retval",
    "brief",
    "throw",
    "throws",
    "note",
    "warning",
    "pre",
    "post",
    "see",
    "sa",
    "details",
    "deprecated",
}
-- Tags that mark a plain /* comment as documentation.
local docTags = {
    "param",
    "tparam",
    "return",
    "returns",
    "retval",
    "brief",
    "throw",
    "throws",
    "note",
    "warning",
    "pre",
    "post",
    "see",
    "sa",
}
-- Tags that mark a // comment as documentation.
local lineTags =
    { "brief", "param", "tparam", "return", "returns", "retval", "throw", "throws", "note", "see", "pre", "post" }
-- Preferred spellings of synonymous commands.
local canonical = { returns = "return", throw = "throws", sa = "see" }
local knownCommands = {}
for _, command in ipairs(commands) do
    knownCommands[command] = true
end
-- Default message for each finding category.
local labels = {
    ["triple-slash"] = "use a /** ... */ block instead of ///",
    ["qt-member"] = "use ///< instead of //!<",
    ["qt-line"] = "use a /** ... */ block instead of //!",
    ["block-member"] = "use ///< instead of /**<",
    ["qt-block-member"] = "use ///< instead of /*!<",
    ["doc-in-line-comment"] = "use a /** ... */ block for documentation, not //",
    ["qt-comment"] = "use /** instead of /*!",
    ["single-line-block"] = "expand one-line /** ... */ to a multi-line block (markers @{ @} @cond @endcond @file may stay)",
    ["text-on-opener"] = "move text off the /** opener line",
    ["bare-continuation"] = "prefix continuation lines with \" * \"",
    ["over-indented"] = "first content line is over-indented",
    ["over-indented-tag"] = "Doc comment tag over-indented; use a single space after \"*\"",
    ["combined-marker"] = "scope marker @{ / @} should be its own single-line /** @{ */ block",
    ["content-on-closer"] = "move content off the closing */ line",
    ["plain-block-doc"] = "documentation comment must open with /** not /*",
    ["tag-order"] = "block tags out of order; expected @tparam, then @param, then @return",
}

local function trim(s) return s:match("^%s*(.-)%s*$") end

local function starts(s, prefix) return s:sub(1, #prefix) == prefix end

-- Gather literal ranges and source comments in one syntax-tree traversal.
local function sourceNodes(root)
    local literals, comments = {}, {}
    if not root then return literals, comments end
    local function visit(node)
        local kind = node:type()
        if kind == "string_literal" or kind == "raw_string_literal" or kind == "char_literal" then
            literals[#literals + 1] = { first = node:startByte(), last = node:endByte() }
            return
        end
        if kind == "comment" then
            comments[#comments + 1] = node
            return
        end
        for index = 0, node:childCount() - 1 do
            visit(node:child(index))
        end
    end
    visit(root)
    return literals, comments
end

-- Hide literal contents while preserving line numbers. Documentation-like text in
-- test snippets and raw strings is data, not a comment in the containing file.
local function withoutLiterals(source, ranges)
    table.sort(ranges, function(a, b) return a.first < b.first end)
    local parts, nextByte = {}, 1
    for _, range in ipairs(ranges) do
        if range.first + 1 >= nextByte then
            parts[#parts + 1] = source:sub(nextByte, range.first)
            parts[#parts + 1] = source:sub(range.first + 1, range.last):gsub("[^\n]", " ")
            nextByte = range.last + 1
        end
    end
    parts[#parts + 1] = source:sub(nextByte)
    return table.concat(parts)
end

-- The first command in list that appears in s after prefix (@ or a backslash).
local function commandIn(s, prefix, list)
    for _, cmd in ipairs(list) do
        local pattern = prefix .. cmd:gsub("([^%w])", "%%%1") .. "%f[^%w_]"
        if s:find(pattern) then return cmd end
    end
end

-- Grouping and file markers may stay on one-line /** ... */ comments.
local function marker(inner)
    return inner == "@{"
        or inner == "@}"
        or inner == "@endcond"
        or inner == "@cond"
        or starts(inner, "@cond ")
        or inner == "@file"
        or starts(inner, "@file ")
end

-- Return { line, category, message } findings for one source file.
local function scanFindings(source)
    local lines, findings = {}, {}
    for line in (source .. "\n"):gmatch("(.-)\n") do
        lines[#lines + 1] = line
    end

    local function add(line, category, message)
        findings[#findings + 1] = { line = line, category = category, message = message or labels[category] }
    end

    -- Report backslash commands and non-canonical spellings on a comment line.
    local function flagCommands(raw, stripped, line)
        if not (starts(stripped, "*") or starts(stripped, "//") or starts(stripped, "/*")) then return end
        local cmd = commandIn(raw, "\\", commands)
        if cmd then add(line, "backslash-command", "use @" .. (canonical[cmd] or cmd) .. " instead of \\" .. cmd) end
        for _, wrong in ipairs({ "returns", "throw", "sa" }) do
            if commandIn(raw, "@", { wrong }) then
                add(line, "wrong-command", "use @" .. canonical[wrong] .. " instead of @" .. wrong)
            end
        end
    end

    -- Check one line inside a /** block; returns true when it is a proper " * " line.
    local function bodyLine(raw, line, first)
        local body = trim(raw)
        if body ~= "" and not starts(body, "*") then add(line, "bare-continuation") end
        if starts(body, "*") then
            if first and raw:match("^%s*%*%s%s+%S") then add(line, "over-indented") end
            if body:match("^%*%s%s+@") and commandIn(body, "@", blockTags) then add(line, "over-indented-tag") end
            if body:match("^%*%s*@[{}]%s*$") then add(line, "combined-marker") end
            local prose = body:match("^%*%s(Returns):%s*$")
                or body:match("^%*%s(Throws):%s*$")
                or body:match("^%*%s(Exceptions):%s*$")
            if prose then
                add(
                    line,
                    "prose-label",
                    "use "
                        .. (prose == "Returns" and "@return" or "@throws")
                        .. " instead of prose \""
                        .. prose
                        .. ":\""
                )
            end
        end
        return starts(body, "*")
    end

    -- Scan line by line. in_plain is set while inside an ordinary /* comment, which is skipped.
    local i, inPlain = 1, false
    while i <= #lines do
        local raw, stripped = lines[i], trim(lines[i])
        if inPlain then
            inPlain = not raw:find("*/", 1, true)
            i = i + 1
        else
            flagCommands(raw, stripped, i)
            local lineKind
            if starts(stripped, "///") and not starts(stripped, "////") and not starts(stripped, "///<") then
                lineKind = "triple-slash"
            elseif raw:find("//!<", 1, true) then
                lineKind = "qt-member"
            elseif starts(stripped, "//!") then
                lineKind = "qt-line"
            elseif raw:find("/**<", 1, true) then
                lineKind = "block-member"
            elseif raw:find("/*!<", 1, true) then
                lineKind = "qt-block-member"
            elseif starts(stripped, "//") and commandIn(stripped, "@", lineTags) then
                lineKind = "doc-in-line-comment"
            end
            if lineKind then
                add(i, lineKind)
                i = i + 1
            elseif
                (
                    starts(stripped, "/**")
                    and not starts(stripped, "/***")
                    and not starts(stripped, "/**/")
                    and not starts(stripped, "/**<")
                ) or (starts(stripped, "/*!") and not starts(stripped, "/*!<"))
            then
                local start, qt = i, starts(stripped, "/*!")
                local close = raw:find("*/", raw:find("/*", 1, true) + 2, true)
                if close then
                    local open = raw:find("/*", 1, true)
                    local inner = trim(raw:sub(open + 3, close - 1))
                    if qt then add(start, "qt-comment") end
                    if inner ~= "" and not marker(inner) then add(start, "single-line-block") end
                    i = i + 1
                else
                    if qt then add(start, "qt-comment") end
                    local open = raw:find("/*", 1, true)
                    if trim(raw:sub(open + 3)) ~= "" then add(start, "text-on-opener") end
                    i = i + 1
                    local first, tagLines = true, {}
                    while i <= #lines and not lines[i]:find("*/", 1, true) do
                        local b = trim(lines[i])
                        flagCommands(lines[i], b, i)
                        local tag = b:match("^%*%s*@(tparam)%f[^%w_]")
                            or b:match("^%*%s*@(param)%f[^%w_]")
                            or b:match("^%*%s*@(return)%f[^%w_]")
                            or b:match("^%*%s*@(returns)%f[^%w_]")
                            or b:match("^%*%s*@(retval)%f[^%w_]")
                        if tag then
                            -- Record where each of @tparam, @param, and @return first appears.
                            local key = canonical[tag] or (tag == "retval" and "return" or tag)
                            tagLines[key] = tagLines[key] or i
                        end
                        if bodyLine(lines[i], i, first) then first = false end
                        i = i + 1
                    end
                    if i <= #lines then
                        flagCommands(lines[i], trim(lines[i]), i)
                        local before = trim(lines[i]:sub(1, lines[i]:find("*/", 1, true) - 1))
                        if before ~= "" and before ~= "*" then add(i, "content-on-closer") end
                        i = i + 1
                    end
                    local a, b, c = tagLines.tparam, tagLines.param, tagLines["return"]
                    if (a and b and a > b) or (a and c and a > c) or (b and c and b > c) then
                        add(math.min(a or math.huge, b or math.huge, c or math.huge), "tag-order")
                    end
                end
            elseif starts(stripped, "/*") then
                local start, pieces = i, {}
                repeat
                    pieces[#pieces + 1] = lines[i]
                    if i ~= start then flagCommands(lines[i], trim(lines[i]), i) end
                    local closed = lines[i]:find("*/", 1, true)
                    i = i + 1
                    if closed then break end
                until i > #lines
                if commandIn(table.concat(pieces, "\n"), "@", docTags) then add(start, "plain-block-doc") end
            else
                local open = raw:find("/*", 1, true)
                if open and not starts(stripped, "//") and not raw:find("*/", open + 2, true) then inPlain = true end
                i = i + 1
            end
        end
    end
    return findings
end

-- Build one replacement per comment span, so spelling and layout changes never overlap.
local function scanFixes(source, nodes)
    local fixes = {}
    local seen = {}
    local function addFix(first, last, text)
        local key = first:startByte() .. ":" .. last:endByte()
        if seen[key] then
            assert(seen[key] == text, "different doc-style fixes target the same source span")
            return
        end
        seen[key] = text
        fixes[#fixes + 1] = { first = first, last = last, text = text }
    end
    local newline = source:find("\r\n", 1, true) and "\r\n" or "\n"
    local function normalizeCommands(text)
        local updated = text:gsub("\\([%a]+)%f[^%w_]", function(command)
            if knownCommands[command] then return "@" .. (canonical[command] or command) end
            return "\\" .. command
        end)
        updated = updated:gsub("@([%a]+)%f[^%w_]", function(command)
            if canonical[command] then return "@" .. canonical[command] end
            return "@" .. command
        end)
        return updated
    end

    local function tripleIndent(node)
        local text = node:text(source)
        if text:sub(1, 3) ~= "///" or text:sub(1, 4) == "////" or text:sub(1, 4) == "///<" then return nil end
        local lineStart = node:startByte() - node:startPoint().column
        local prefix = source:sub(lineStart + 1, node:startByte())
        local lineEnd = source:find("\n", node:endByte() + 1, true) or (#source + 1)
        local suffix = source:sub(node:endByte() + 1, lineEnd - 1)
        if not prefix:match("^[ \t]*$") or not suffix:match("^[ \t\r]*$") then return nil end
        local content = trim(text:sub(4))
        if marker(content) then return nil end
        return prefix
    end

    -- Normalize the layout of a standalone multi-line block without touching prose inside it.
    local function normalizeBlock(node, text)
        if not text:find("[\r\n]") or text:sub(1, 3) ~= "/**" then return text end
        local lineStart = node:startByte() - node:startPoint().column
        local indent = source:sub(lineStart + 1, node:startByte())
        local lineEnd = source:find("\n", node:endByte() + 1, true) or (#source + 1)
        local suffix = source:sub(node:endByte() + 1, lineEnd - 1)
        if not indent:match("^[ \t]*$") or not suffix:match("^[ \t\r]*$") then return text end

        local lines = {}
        for line in (text:gsub("\r\n", "\n") .. "\n"):gmatch("(.-)\n") do
            lines[#lines + 1] = line
        end
        local opener = lines[1]:sub(4)
        if trim(opener) ~= "" then
            lines[1] = "/**"
            table.insert(lines, 2, indent .. " * " .. trim(opener))
        end

        local closer = lines[#lines]
        local before = closer:match("^(.-)%*/$")
        if before and trim(before) ~= "" and trim(before) ~= "*" then
            lines[#lines] = before:gsub("%s+$", "")
            lines[#lines + 1] = indent .. " */"
        end

        for index = 2, #lines - 1 do
            local line = lines[index]
            local body = trim(line)
            if body ~= "" then
                if body:sub(1, 1) ~= "*" then
                    local relative = line:sub(1, #indent) == indent and line:sub(#indent + 1) or nil
                    if relative then lines[index] = indent .. " * " .. relative end
                elseif
                    (index == 2 and line:match("^%s*%*%s%s+%S"))
                    or (body:match("^%*%s%s+@") and commandIn(body, "@", blockTags))
                then
                    lines[index] = indent .. " * " .. trim(body:sub(2))
                end
            end
        end
        return table.concat(lines, newline)
    end

    table.sort(nodes, function(a, b) return a:startByte() < b:startByte() end)

    local index = 1
    while index <= #nodes do
        local node = nodes[index]
        local indent = tripleIndent(node)
        if indent then
            local last = index
            while last < #nodes do
                local following = nodes[last + 1]
                local gapNewline = nodes[last]:text(source):sub(-1) == "\r" and "\n" or newline
                if
                    tripleIndent(following) ~= indent
                    or following:startPoint().row ~= nodes[last]:endPoint().row + 1
                    or source:sub(nodes[last]:endByte() + 1, following:startByte()) ~= gapNewline .. indent
                then
                    break
                end
                last = last + 1
            end
            local lines = {}
            for item = index, last do
                local content = nodes[item]:text(source):sub(4):gsub("\r$", ""):gsub("^ ", "")
                content = normalizeCommands(content)
                lines[#lines + 1] = " *" .. (content ~= "" and " " .. content or "")
            end
            local trailingCR = nodes[last]:text(source):sub(-1) == "\r" and "\r" or ""
            addFix(
                node,
                nodes[last],
                "/**"
                    .. newline
                    .. indent
                    .. table.concat(lines, newline .. indent)
                    .. newline
                    .. indent
                    .. " */"
                    .. trailingCR
            )
            index = last + 1
        else
            local original = node:text(source)
            local updated = normalizeCommands(original)

            if updated:sub(1, 4) == "//!<" then
                updated = "///<" .. updated:sub(5)
            elseif (updated:sub(1, 4) == "/**<" or updated:sub(1, 4) == "/*!<") and not updated:find("[\r\n]") then
                local content = updated:match("^/%*[%*!]<%s*(.-)%s*%*/$")
                if content then updated = "///<" .. (content ~= "" and " " .. content or "") end
            end

            if updated:sub(1, 3) == "/*!" then updated = "/**" .. updated:sub(4) end
            if updated:sub(1, 2) == "/*" and updated:sub(1, 3) ~= "/**" and commandIn(updated, "@", docTags) then
                updated = "/**" .. updated:sub(3)
            end

            local inner = updated:match("^/%*%*%s*(.-)%s*%*/$")
            if inner and inner ~= "" and not marker(inner) and not updated:find("[\r\n]") then
                local lineStart = node:startByte() - node:startPoint().column
                local prefix = source:sub(lineStart + 1, node:startByte())
                local lineEnd = source:find("\n", node:endByte() + 1, true) or (#source + 1)
                local suffix = source:sub(node:endByte() + 1, lineEnd - 1)
                if prefix:match("^%s*$") and suffix:match("^%s*$") then
                    updated = "/**" .. newline .. prefix .. " * " .. inner .. newline .. prefix .. " */"
                end
            end

            updated = normalizeBlock(node, updated)

            if updated ~= original then addFix(node, node, updated) end
            index = index + 1
        end
    end
    return fixes
end

-- The lint runner uses both results from one tree walk. Other callers may request findings alone.
function M.analyze(source, root)
    local literals, comments = sourceNodes(root)
    return scanFindings(withoutLiterals(source, literals)), scanFixes(source, comments)
end

function M.check(source, root)
    local literals = sourceNodes(root)
    return scanFindings(withoutLiterals(source, literals))
end

return M
