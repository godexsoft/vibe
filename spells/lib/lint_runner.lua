-- One scan and project for the selected, independently loaded lint checks.
-- Each check module in lint_checks/ exports run(env), where env holds args, project, and the check's own
-- targets and targetSet after ignore rules.
-- It returns a list of findings ({ file, line, [column], rule, message, [fix] }) for the runner to print, or
-- reports on its own and returns true or false. A finding's fix is a vibe.addFixit spec that the runner registers,
-- so fix=preview and fix=apply cover every check.
local M = {}
local nolint = dofile((... or vibe.spellDir) .. "/lib/nolint.lua")

-- Every module under a lint_checks directory is a check: the bundled ones beside this runner, then the project's
-- under <root>/.spells/lib/lint_checks/. A module exports name, run(env), and optional
-- tree/documentation/groupDocs/flow flags. Callers pass the bundled spell directory because a spell cast by path,
-- such as a test, has its own vibe.spellDir.
local bundledDir = ... or vibe.spellDir
local args = vibe.args or {}
local projectDir = (args.root or vibe.root or ".") .. "/.spells"
local checks = {}
local byName = {}

local function discover(baseDir)
    local found = vibe.findFiles({ baseDir .. "/lib/lint_checks" }, { ".*\\.lua$" })
    if found:has_error() then return end
    local paths = found:value()
    table.sort(paths)
    for _, path in ipairs(paths) do
        local check = dofile(path)
        assert(
            type(check) == "table" and type(check.name) == "string" and type(check.run) == "function",
            path .. " must export name and run(env)"
        )
        assert(not byName[check.name], "Duplicate lint check: " .. check.name)
        check.path = path
        check.baseDir = baseDir
        checks[#checks + 1] = check
        byName[check.name] = check
    end
end

discover(bundledDir)
discover(projectDir)

-- The checks named by a `:`-separated selection: names, or `*` followed by `-name` exclusions.
function M.select_checks(expression)
    assert(expression ~= "", "checks must not be empty")
    local selected = {}
    local first = true
    local all = false
    for token in (expression .. ":"):gmatch("(.-):") do
        assert(token ~= "", "checks contains an empty name")
        if token == "*" then
            assert(first, "'*' must be the first check")
            all = true
            for _, check in ipairs(checks) do
                selected[check.name] = true
            end
        elseif token:sub(1, 1) == "-" then
            assert(all, "check exclusions require leading '*'")
            local name = token:sub(2)
            assert(byName[name], "Unknown check: " .. name)
            selected[name] = nil
        else
            assert(not all, "after '*' only exclusions are allowed")
            assert(byName[token], "Unknown check: " .. token)
            selected[token] = true
        end
        first = false
    end
    local ordered = {}
    for _, check in ipairs(checks) do
        if selected[check.name] then ordered[#ordered + 1] = check end
    end
    assert(#ordered > 0, "No checks selected")
    return ordered
end

local function split(text, separator)
    local items = {}
    for item in (text or ""):gmatch("[^" .. separator .. "]+") do
        items[#items + 1] = item
    end
    return items
end

local function findFiles(paths)
    local dirs = split(paths, ":")
    assert(#dirs > 0, "paths must contain a source directory")
    return vibe.findFiles(dirs, { ".*\\.(h|hh|hpp|hxx|ipp|cpp|cc|cxx)$" }):value()
end

-- Whether a file lies at or below path, which may be relative to any scanned root, as tests/fixtures is.
function M.within(file, path)
    path = path:gsub("^%./", ""):gsub("/+$", "")
    file = file:gsub("^%./", "")
    return file == path
        or file:sub(1, #path + 1) == path .. "/"
        or file:find("/" .. path .. "/", 1, true) ~= nil
        or file:sub(-#path - 1) == "/" .. path
end

local function removeExcluded(files, excluded)
    if not excluded or excluded == "" then return files end
    local paths = split(excluded, ":")
    local result = {}
    for _, file in ipairs(files) do
        local skip = false
        for _, path in ipairs(paths) do
            if M.within(file, path) then
                skip = true
                break
            end
        end
        if not skip then result[#result + 1] = file end
    end
    return result
end

-- Whether a scan root lies strictly below path, such as tests/fixtures/optional_access below tests/fixtures.
local function below(root, path)
    path = path:gsub("^%./", ""):gsub("/+$", "")
    root = root:gsub("^%./", ""):gsub("/+$", "")
    return M.within(root, path) and root ~= path and root:sub(-#path - 1) ~= "/" .. path
end

-- The ignore rules that apply to this run, each with the set of checks it covers. A rule path is dropped when a
-- scan root lies strictly below it, so `paths=tests/fixtures/optional_access` still checks those files, while
-- `paths=tests` keeps a rule for tests.
function M.active_ignores(ignores, roots)
    local active = {}
    for index, rule in ipairs(ignores or {}) do
        assert(type(rule.paths) == "table" and #rule.paths > 0, ("ignore rule %d has no paths"):format(index))
        assert(type(rule.checks) == "table" and #rule.checks > 0, ("ignore rule %d has no checks"):format(index))
        local covered = {}
        for _, name in ipairs(rule.checks) do
            assert(name == "*" or byName[name], ("ignore rule %d names unknown check: %s"):format(index, name))
            covered[name] = true
        end
        local paths = {}
        for _, path in ipairs(rule.paths) do
            local targeted = false
            for _, root in ipairs(roots) do
                targeted = targeted or below(root, path)
            end
            if not targeted then paths[#paths + 1] = path end
        end
        if #paths > 0 then
            active[#active + 1] = {
                paths = paths,
                checks = rule.checks,
                covers = function(check) return covered["*"] or covered[check.name] end,
            }
        end
    end
    return active
end

local function ignored(file, rule)
    for _, path in ipairs(rule.paths) do
        if M.within(file, path) then return true end
    end
    return false
end

local function sortedUnique(files)
    local seen, result = {}, {}
    for _, file in ipairs(files) do
        if not seen[file] then
            seen[file] = true
            result[#result + 1] = file
        end
    end
    table.sort(result)
    return result
end

local function emit(check, findings, suppressed)
    table.sort(findings, function(a, b)
        if a.file ~= b.file then return a.file < b.file end
        if a.line ~= b.line then return a.line < b.line end
        if (a.column or 0) ~= (b.column or 0) then return (a.column or 0) < (b.column or 0) end
        return (a.rule or "") < (b.rule or "")
    end)
    local count = 0
    for _, finding in ipairs(findings) do
        if not suppressed(finding.file, finding.line, check.name) then
            local location = ("%s:%d"):format(finding.file, finding.line)
            if finding.column then location = location .. ":" .. finding.column end
            vibe.message("warn", ("%s: %s: %s"):format(location, finding.rule, finding.message))
            if finding.fix and vibe.addFixit then vibe.addFixit(finding.fix) end
            count = count + 1
        end
    end
    vibe.message("info", ("%s: %d finding(s)"):format(check.name, count))
    return count > 0
end

-- Run the selected checks. options.checks overrides the `checks` argument; options.paths replaces the default
-- `src` scan when no `paths` argument is given; options.ignores lists rules of the
-- form { paths = { ... }, checks = { ... } } naming paths that those checks skip; options.settings maps a check
-- name to default arguments, which command-line arguments override.
function M.run(options)
    options = options or {}
    local args = vibe.args or {}
    local enabled = M.select_checks(options.checks or args.checks or "*")
    local needs = { tree = false, documentation = false, groupDocs = false, flow = false }
    local flowCount = 0
    for _, check in ipairs(enabled) do
        for key in pairs(needs) do
            needs[key] = needs[key] or check[key] == true
        end
        if check.flow then flowCount = flowCount + 1 end
    end
    assert(not (flowCount > 1 and args.report), "Use optional_report and move_report when both flow checks run")

    local paths = args.paths or options.paths or "src"
    local roots = args.files and {} or split(paths, ":")
    local scanned = args.files and split(vibe.readFile(args.files):value(), "\n") or findFiles(paths)
    scanned = sortedUnique(removeExcluded(scanned, args.exclude))
    assert(#scanned > 0, "No C++ files to check")

    -- Each check gets the scanned files that none of its ignore rules match.
    -- ignores=off runs every check on every scanned file.
    local ignores = M.active_ignores(args.ignores ~= "off" and options.ignores or nil, roots)
    for _, rule in ipairs(ignores) do
        local count = 0
        for _, file in ipairs(scanned) do
            if ignored(file, rule) then count = count + 1 end
        end
        if count > 0 then
            vibe.message(
                "info",
                ("Ignoring %d file(s) under %s for %s"):format(
                    count,
                    table.concat(rule.paths, ", "),
                    rule.checks[1] == "*" and "every check" or table.concat(rule.checks, ", ")
                )
            )
        end
    end
    local targetsOf, used, treeFiles = {}, {}, {}
    for _, check in ipairs(enabled) do
        local targets = {}
        for _, file in ipairs(scanned) do
            local skip = false
            for _, rule in ipairs(ignores) do
                skip = skip or (rule.covers(check) and ignored(file, rule))
            end
            if not skip then
                targets[#targets + 1] = file
                used[#used + 1] = file
                if check.tree then treeFiles[#treeFiles + 1] = file end
            end
        end
        targetsOf[check.name] = targets
    end
    used = sortedUnique(used)
    assert(#used > 0, "Ignore rules in spells/lint.lua skip every scanned file; pass ignores=off to check them")

    -- Only files some check reads are parsed; symbol files and discovered includes only inform lookup.
    local sources
    if needs.flow and args.discover == "includes" then
        sources = { targets = used, discover = "includes" }
    else
        sources = args.symbols and findFiles(args.symbols) or {}
        for _, file in ipairs(used) do
            sources[#sources + 1] = file
        end
        sources = sortedUnique(sources)
    end
    local project = vibe.project(sources, {
        documentation = needs.documentation,
        distributeGroupDocs = needs.groupDocs,
        trees = needs.tree and sortedUnique(treeFiles) or false,
    }):value()

    local suppressionRules, suppressionIssues = {}, {}
    local function suppressed(file, line, check)
        if not suppressionRules[file] then
            suppressionRules[file], suppressionIssues[file] = nolint.parse(project:source(file))
        end
        return nolint.suppressed(suppressionRules[file], line, check)
    end

    local found = false
    for _, check in ipairs(enabled) do
        local checkArgs = {}
        for key, value in pairs(options.settings and options.settings[check.name] or {}) do
            checkArgs[key] = value
        end
        for key, value in pairs(args) do
            checkArgs[key] = value
        end
        if check.name == "optional-access" then
            checkArgs.report = args.optional_report or args.report
        elseif check.name == "use-after-move" then
            checkArgs.report = args.move_report or args.report
        end
        local targets = targetsOf[check.name]
        local targetSet = {}
        for _, target in ipairs(targets) do
            targetSet[target] = true
        end
        if #targets == 0 then
            vibe.message("info", ("%s: every file is ignored"):format(check.name))
        else
            local plugin = dofile(check.path)
            local originalMessage = vibe.message
            local originalAddFixit = vibe.addFixit
            local warnings = 0
            vibe.message = function(level, message)
                if level == "warn" then
                    local file, line = message:match("^(.-):(%d+):")
                    if file and suppressed(file, tonumber(line), check.name) then return end
                    warnings = warnings + 1
                end
                return originalMessage(level, message)
            end
            if originalAddFixit then
                vibe.addFixit = function(fix)
                    for _, edit in ipairs(fix.edits or {}) do
                        if edit.file and edit.startByte then
                            local prefix = project:source(edit.file):sub(1, edit.startByte)
                            local _, lines = prefix:gsub("\n", "")
                            if suppressed(edit.file, lines + 1, check.name) then return end
                        end
                    end
                    return originalAddFixit(fix)
                end
            end
            local ok, result = pcall(plugin.run, {
                args = checkArgs,
                targets = targets,
                targetSet = targetSet,
                project = project,
                baseDir = check.baseDir,
            })
            vibe.message = originalMessage
            vibe.addFixit = originalAddFixit
            if not ok then error(result) end
            if result == false then
                found = warnings > 0 or found
            elseif type(result) == "table" then
                found = emit(check, result, suppressed) or found
            end
        end
    end
    for _, file in ipairs(used) do
        if not suppressionRules[file] then
            suppressionRules[file], suppressionIssues[file] = nolint.parse(project:source(file))
        end
        for _, issue in ipairs(suppressionIssues[file]) do
            vibe.message("warn", ("%s:%d: nolint: %s"):format(file, issue.line, issue.message))
            found = true
        end
    end
    vibe.message("info", ("Ran %d check(s) on %d files"):format(#enabled, #used))
    return not found
end

return M
