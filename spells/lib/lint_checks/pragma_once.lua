-- Require a single, first-line header guard convention.
local M = { name = "pragma-once", scope = "file" }

function M.run(env)
    local findings = {}
    for _, file in ipairs(env.targets) do
        if file:match("%.h$") or file:match("%.hh$") or file:match("%.hpp$") or file:match("%.hxx$") then
            local source = env.project:source(file)
            local first = source:match("^([^\r\n]*)")
            local newline = source:find("\r\n", 1, true) and "\r\n" or "\n"
            if first ~= "#pragma once" then
                findings[#findings + 1] = {
                    file = file,
                    line = 1,
                    rule = M.name,
                    message = "put #pragma once on the first line of every header",
                }
            end
            local lines, starts = {}, {}
            local offset = 0
            for text in (source .. "\n"):gmatch("(.-)\n") do
                lines[#lines + 1] = text
                starts[#starts + 1] = offset
                offset = offset + #text + 1
            end
            local function lineEnd(line)
                local after = starts[line] + #lines[line]
                return source:sub(after + 1, after + 1) == "\n" and after + 1 or #source
            end
            local convertedGuard = false
            for line, text in ipairs(lines) do
                local guard = text:match("^%s*#%s*ifndef%s+([%w_]+)%s*$")
                    or text:match("^%s*#%s*if%s+!%s*defined%s*%(%s*([%w_]+)%s*%)%s*$")
                local nextLine = line + 1
                while lines[nextLine] and (lines[nextLine]:match("^%s*$") or lines[nextLine]:match("^%s*//")) do
                    nextLine = nextLine + 1
                end
                if guard and lines[nextLine] and lines[nextLine]:match("^%s*#%s*define%s+([%w_]+)%s*$") == guard then
                    findings[#findings + 1] = {
                        file = file,
                        line = line,
                        rule = M.name,
                        message = "use #pragma once instead of an ifndef header guard",
                    }
                    local eligible = line == 1
                        or (
                            first == "#pragma once"
                            and line > 1
                            and source:sub(lineEnd(1) + 1, starts[line]):match("^%s*$")
                        )
                    if eligible and nextLine == line + 1 and not convertedGuard then
                        local depth, closing = 1, nil
                        for index = nextLine + 1, #lines do
                            local directive = lines[index]:match("^%s*#%s*([%w_]+)")
                            if directive == "if" or directive == "ifdef" or directive == "ifndef" then
                                depth = depth + 1
                            elseif directive == "endif" then
                                depth = depth - 1
                                if depth == 0 then
                                    closing = index
                                    break
                                end
                            elseif
                                depth == 1
                                and (
                                    directive == "else"
                                    or directive == "elif"
                                    or directive == "elifdef"
                                    or directive == "elifndef"
                                )
                            then
                                break
                            end
                        end
                        if
                            closing
                            and (lines[closing]:match("^%s*#%s*endif%s*$") or lines[closing]:match(
                                "^%s*#%s*endif%s*//[^\r]*\r?$"
                            ) or lines[closing]:match("^%s*#%s*endif%s*/%*.-%*/%s*$"))
                            and source:sub(lineEnd(closing) + 1):match("^%s*$")
                        then
                            convertedGuard = true
                            -- The blank lines that separated the guard from the body go with it.
                            local bodyFirst = nextLine + 1
                            while bodyFirst < closing and lines[bodyFirst]:match("^%s*$") do
                                bodyFirst = bodyFirst + 1
                            end
                            local bodyLast = closing - 1
                            while bodyLast >= bodyFirst and lines[bodyLast]:match("^%s*$") do
                                bodyLast = bodyLast - 1
                            end
                            local opening = bodyFirst < closing and starts[bodyFirst] or starts[closing]
                            local pragma = "#pragma once" .. newline
                            if bodyLast >= bodyFirst then pragma = pragma .. newline end
                            if vibe.fixits then
                                vibe.fixits.add({
                                    title = "Replace include guard with #pragma once",
                                    edits = {
                                        {
                                            file = file,
                                            startByte = starts[line],
                                            endByte = opening,
                                            text = first == "#pragma once" and "" or pragma,
                                        },
                                        {
                                            file = file,
                                            startByte = bodyLast >= bodyFirst and lineEnd(bodyLast) or opening,
                                            endByte = lineEnd(closing),
                                            text = "",
                                        },
                                    },
                                })
                            end
                        end
                    end
                end
            end
            if first ~= "#pragma once" and not convertedGuard and vibe.fixits then
                vibe.fixits.add({
                    title = "Insert #pragma once",
                    edits = { vibe.fixits.insert(file, 0, "#pragma once" .. newline .. newline) },
                })
            end
        end
    end
    return findings
end

return M
