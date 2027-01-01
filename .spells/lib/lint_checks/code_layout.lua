-- code-layout: initializer, access label, and blank line layout.
local M = {}
M.name = "code-layout"
M.tree = true

function M.run(env)
    local check = dofile(env.baseDir .. "/lib/code_layout.lua")
    local findings = {}
    for _, file in ipairs(env.targets) do
        local source = env.project:source(file)
        if source:find("%S") then
            local newline = source:find("\r\n", 1, true) and "\r\n" or "\n"
            local function addSpacingFix(byte, rule)
                if vibe.fixits then
                    vibe.fixits.add({
                        title = "Add blank line for " .. rule,
                        edits = { vibe.fixits.insert(file, byte, newline) },
                    })
                end
            end
            local function addReplacementFix(first, last, text, rule)
                if vibe.fixits then
                    vibe.fixits.add({
                        title = "Fix " .. rule,
                        edits = { { file = file, startByte = first, endByte = last, text = text } },
                    })
                end
            end
            for _, finding in
                ipairs(check.check(source, env.project:tree(file):rootNode(), addSpacingFix, addReplacementFix))
            do
                finding.file = file
                findings[#findings + 1] = finding
            end
        end
    end
    return findings
end

return M
