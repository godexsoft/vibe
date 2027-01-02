-- doc-style: doc comment layout, command spelling, and tag order.
local M = {}
M.name = "doc-style"
M.scope = "file"
M.tree = true

function M.run(env)
    local check = dofile(env.baseDir .. "/lib/doc_comment_style.lua")
    local findings = {}
    for _, file in ipairs(env.targets) do
        local source = env.project:source(file)
        local root = env.project:tree(file):rootNode()
        local issues, fixes = check.analyze(source, root)
        for _, finding in ipairs(issues) do
            finding.file = file
            finding.rule = finding.category
            findings[#findings + 1] = finding
        end
        if vibe.fixits then
            for _, fix in ipairs(fixes) do
                vibe.fixits.add({
                    title = "Normalize documentation comment",
                    edits = { vibe.fixits.replaceSpan(env.project, fix.first, fix.last, fix.text) },
                })
            end
        end
    end
    return findings
end

return M
