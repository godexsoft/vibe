-- use-after-move: uses of variables after std::move or std::forward on some path.
local M = { name = "use-after-move", tree = true, flow = true }

function M.run(env)
    local args = env.args
    local targets = env.targets
    local project = env.project
    local options = {
        moveCalls = args.move_calls,
        reinitMethods = args.reinit_methods,
        smartPointers = args.smart_pointers,
        exitCalls = args.exit_calls,
        outParameters = args.out_parameters ~= "false",
        outParameterCalls = args.out_parameter_calls,
        exceptionPaths = args.exception_paths == "true",
        assertCalls = args.assert_calls,
    }
    local results = project:parallel({
        module = env.baseDir .. "/lib/use_after_move.lua",
        items = targets,
        options = options,
        status = "check",
    })

    local report = { "file\tline\tcolumn\tend_line\tend_column\tname\tmove_line\tmove_column\treason" }
    local count = 0
    for index, file in ipairs(targets) do
        for _, use in ipairs(results[index]) do
            count = count + 1
            local detail = use.reason and (", " .. use.reason) or ""
            vibe.message(
                "warn",
                ("%s:%d:%d: '%s' used after it was moved at line %d%s"):format(
                    file,
                    use.line,
                    use.column,
                    use.name,
                    use.moveLine,
                    detail
                )
            )
            report[#report + 1] = table.concat({
                file,
                use.line,
                use.column,
                use.endLine,
                use.endColumn,
                use.name,
                use.moveLine,
                use.moveColumn,
                use.reason or "",
            }, "\t")
        end
    end

    if args.report then
        local written = vibe.writeFile(args.report, table.concat(report, "\n") .. "\n")
        if written:has_error() then error(written:error()) end
    end
    vibe.message("info", ("Checked %d files: %d uses after a move"):format(#targets, count))
    return count == 0
end

return M
