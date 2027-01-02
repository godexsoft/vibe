-- optional-access: dereferences of optionals that no earlier check covers.
local M = { name = "optional-access", scope = "declarations", tree = true, flow = true }

function M.run(env)
    local args = env.args
    local targets = env.targets
    local project = env.project
    local options = {
        checkMacros = args.check_macros,
        notEqualMacros = args.not_equal_macros,
        falseMacros = args.false_macros,
        lazyMessageMacros = args.lazy_message_macros,
        exitCalls = args.exit_calls,
        types = args.types,
        accessorPairs = args.accessor_pairs ~= "false",
        crossLambdas = args.cross_lambdas ~= "false",
        priorDeref = args.prior_deref ~= "false",
        memberCalls = args.member_calls ~= "false",
    }
    local results = project:parallel({
        module = env.baseDir .. "/lib/optional_access.lua",
        items = targets,
        options = options,
        status = "check",
    })

    local report = { "file\tline\tcolumn\tend_line\tend_column\tstatus\tkind\texpr\treason\tguard_line" }
    local findings = {}
    local counts = { checked = 0, unchecked = 0, unparsed = 0 }
    for index, file in ipairs(targets) do
        for _, access in ipairs(results[index]) do
            counts[access.status] = counts[access.status] + 1
            if access.status == "unchecked" then
                findings[#findings + 1] = {
                    file = file,
                    line = access.line,
                    column = access.column,
                    endLine = access.endLine,
                    endColumn = access.endColumn + 1,
                    rule = M.name,
                    message = ("unchecked access to optional '%s'"):format(access.expr),
                }
            elseif access.status == "checked" and args.show_checked == "true" then
                vibe.log.info(
                    ("%s:%d:%d: '%s' checked at line %d (%s)"):format(
                        file,
                        access.line,
                        access.column,
                        access.expr,
                        access.guardLine or 0,
                        access.reason
                    )
                )
            end
            report[#report + 1] = table.concat({
                file,
                access.line,
                access.column,
                access.endLine,
                access.endColumn,
                access.status,
                access.kind,
                access.expr,
                access.reason or "",
                access.guardLine or "",
            }, "\t")
        end
    end

    if args.report then
        local written = vibe.files.write(args.report, table.concat(report, "\n") .. "\n")
        if written:has_error() then error(written:error()) end
    end
    vibe.log.debug(
        ("Checked %d files: %d optional accesses, %d checked, %d unchecked, %d in unparsed functions"):format(
            #targets,
            counts.checked + counts.unchecked + counts.unparsed,
            counts.checked,
            counts.unchecked,
            counts.unparsed
        )
    )
    return findings
end

return M
