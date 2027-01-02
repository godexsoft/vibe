-- prefer-has-value: optional and expected values tested implicitly as an if condition.
local M = { name = "prefer-has-value", scope = "declarations", tree = true }

function M.run(env)
    local checker = dofile(env.baseDir .. "/lib/explicit_presence.lua")
    local findings = {}
    for _, file in ipairs(env.targets) do
        for _, finding in ipairs(checker.check(env.project, file)) do
            findings[#findings + 1] = {
                file = file,
                line = finding.line,
                column = finding.column,
                endLine = finding.endLine,
                endColumn = finding.endColumn,
                rule = M.name,
                message = ("test '%s' explicitly; use %s"):format(finding.expression, finding.suggestion),
                fix = {
                    title = "Test presence explicitly",
                    edits = {
                        {
                            file = file,
                            startByte = finding.startByte,
                            endByte = finding.endByte,
                            text = finding.replacement,
                        },
                    },
                },
            }
        end
    end
    return findings
end

return M
