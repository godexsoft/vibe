-- One scan and project for the selected, independently loaded lint checks.
-- Each check module in lint_checks/ exports run(env), where env holds args, project, and the check's own
-- targets and targetSet after ignore rules, and declarations(), the declarations in the targets.
-- It returns a list of specs for vibe.findings.add, which the runner registers unless NOLINT covers them. A spec can have
-- a fix, so fix=preview and fix=apply cover every check. A check that cannot run logs an error and returns false.
local M = {}
local nolint = dofile((... or vibe.spellDir) .. "/lib/nolint.lua")
local cleanFiles = dofile((... or vibe.spellDir) .. "/lib/clean_files.lua")

-- Every module under a lint_checks directory is a check: the bundled ones beside this runner, then the project's
-- under <root>/.spells/lib/lint_checks/. A module exports name, run(env), and optional
-- tree/documentation/groupDocs/flow flags. An optional scope lets the runner skip files that were clean before, see
-- clean_files.lua. Callers pass the bundled spell directory because a spell cast by path,
-- such as a test, has its own vibe.spellDir.
local bundledDir = ... or vibe.spellDir
local args = vibe.args or {}
local projectDir = (args.root or vibe.root or ".") .. "/.spells"
local checks = {}
local byName = {}
local function invalid(message) return nil, message end

local function discover(baseDir)
    local found = vibe.files.find({ baseDir .. "/lib/lint_checks" }, { ".*\\.lua$" })
    if found:has_error() then return end
    local paths = found:value()
    table.sort(paths)
    for _, path in ipairs(paths) do
        local check = dofile(path)
        if type(check) ~= "table" or type(check.name) ~= "string" or type(check.run) ~= "function" then
            return invalid(path .. " must export name and run(env)")
        end
        local problem = cleanFiles.problem(check)
        if problem then return invalid(problem) end
        if byName[check.name] then return invalid("Duplicate lint check: " .. check.name) end
        check.path = path
        check.baseDir = baseDir
        checks[#checks + 1] = check
        byName[check.name] = check
    end
end

local _, discoveryError = discover(bundledDir)
if not discoveryError then
    _, discoveryError = discover(projectDir)
end

-- The checks named by a `:`-separated selection: names, or `*` followed by `-name` exclusions.
function M.select_checks(expression)
    if type(expression) ~= "string" then return invalid("checks must be a string") end
    if expression == "" then return invalid("checks must not be empty") end
    local selected = {}
    local first = true
    local all = false
    for token in (expression .. ":"):gmatch("(.-):") do
        if token == "" then return invalid("checks contains an empty name") end
        if token == "*" then
            if not first then return invalid("'*' must be the first check") end
            all = true
            for _, check in ipairs(checks) do
                selected[check.name] = true
            end
        elseif token:sub(1, 1) == "-" then
            if not all then return invalid("check exclusions require leading '*'") end
            local name = token:sub(2)
            if not byName[name] then return invalid("Unknown check: " .. name) end
            selected[name] = nil
        else
            if all then return invalid("after '*' only exclusions are allowed") end
            if not byName[token] then return invalid("Unknown check: " .. token) end
            selected[token] = true
        end
        first = false
    end
    local ordered = {}
    for _, check in ipairs(checks) do
        if selected[check.name] then ordered[#ordered + 1] = check end
    end
    if #ordered == 0 then return invalid("No checks selected") end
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
    if type(paths) ~= "string" then return invalid("paths must be a string") end
    local dirs = split(paths, ":")
    if #dirs == 0 then return invalid("paths must contain a source directory") end
    local found = vibe.files.find(dirs, { ".*\\.(h|hh|hpp|hxx|ipp|cpp|cc|cxx)$" })
    if found:has_error() then return invalid(found:error()) end
    return found:value()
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
    if ignores ~= nil and type(ignores) ~= "table" then return invalid("ignores must be a list of rules") end
    local active = {}
    for index, rule in ipairs(ignores or {}) do
        if type(rule) ~= "table" or type(rule.paths) ~= "table" or #rule.paths == 0 then
            return invalid(("ignore rule %d has no paths"):format(index))
        end
        if type(rule.checks) ~= "table" or #rule.checks == 0 then
            return invalid(("ignore rule %d has no checks"):format(index))
        end
        for _, path in ipairs(rule.paths) do
            if type(path) ~= "string" or path == "" then
                return invalid(("ignore rule %d has an invalid path"):format(index))
            end
        end
        local covered = {}
        for _, name in ipairs(rule.checks) do
            if name ~= "*" and not byName[name] then
                return invalid(("ignore rule %d names unknown check: %s"):format(index, tostring(name)))
            end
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
    local count = 0
    for _, finding in ipairs(findings) do
        if not suppressed(finding.file, finding.line, check.name) then
            finding.check = check.name
            vibe.findings.add(finding)
            count = count + 1
        end
    end
    vibe.log.debug(("%s: %d finding(s)"):format(check.name, count))
    return count > 0
end

-- The declarations and documentation of a check's targets, and every record by name, since the targets can name
-- records of other files. Checks of most files share the project's full context; for a few files of a large project,
-- converting only their declarations is much faster.
local function declarations(project, targets)
    local fields = { "name", "access", "enclosingRecord", "templateParameters" }
    local context, everyRecord
    if #targets * 2 >= #project:files() then
        context = project:context()
        everyRecord = context
    else
        context = project:context({
            categories = {
                "namespaces",
                "classes",
                "structs",
                "unions",
                "concepts",
                "enums",
                "typeAliases",
                "variables",
                "files",
                "macros",
                "modules",
                "functions",
                "memberFunctions",
                "documentationDiagnostics",
            },
            files = targets,
        })
        everyRecord = project:context({
            categories = { "classes", "structs", "unions" },
            fields = { classes = fields, structs = fields, unions = fields },
        })
    end
    local records = {}
    for _, category in ipairs({ "classes", "structs", "unions" }) do
        for _, record in ipairs(everyRecord[category]) do
            if record.name ~= "" then records[record.name] = record end
        end
    end
    return context, records
end

-- Run the selected checks. options.checks overrides the `checks` argument; options.paths replaces the default
-- `src` scan when no `paths` argument is given; options.ignores lists rules of the
-- form { paths = { ... }, checks = { ... } } naming paths that those checks skip; options.settings maps a check
-- name to default arguments, which command-line arguments override.
function M.run(options)
    options = options or {}
    local args = vibe.args or {}
    if discoveryError then vibe.log.fatal(discoveryError) end
    local enabled, selectionError = M.select_checks(options.checks or args.checks or "*")
    if not enabled then vibe.log.fatal(selectionError) end
    local needs = { tree = false, documentation = false, groupDocs = false, flow = false }
    local flowCount = 0
    for _, check in ipairs(enabled) do
        for key in pairs(needs) do
            needs[key] = needs[key] or check[key] == true
        end
        if check.flow then flowCount = flowCount + 1 end
    end
    if flowCount > 1 and args.report then
        vibe.log.fatal("Use optional_report and move_report when both flow checks run")
    end

    local paths = args.paths or options.paths or "src"
    local roots = args.files and {} or split(paths, ":")
    local scanned, scanError
    if args.files then
        local contents = vibe.files.read(args.files)
        if contents:has_error() then vibe.log.fatal(contents:error()) end
        scanned = split(contents:value(), "\n")
    else
        scanned, scanError = findFiles(paths)
        if not scanned then vibe.log.fatal(scanError) end
    end
    scanned = sortedUnique(removeExcluded(scanned, args.exclude))
    if #scanned == 0 then vibe.log.fatal("No C++ files to check") end

    -- Each check gets the scanned files that none of its ignore rules match.
    -- ignores=off runs every check on every scanned file.
    local ignores, ignoreError = M.active_ignores(args.ignores ~= "off" and options.ignores or nil, roots)
    if not ignores then vibe.log.fatal(ignoreError) end
    for _, rule in ipairs(ignores) do
        local count = 0
        for _, file in ipairs(scanned) do
            if ignored(file, rule) then count = count + 1 end
        end
        if count > 0 then
            vibe.log.debug(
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
    if #used == 0 then
        vibe.log.fatal("Ignore rules in spells/lint.lua skip every scanned file; pass ignores=off to check them")
    end

    -- The arguments of one check: its settings, which the command line overrides.
    local function settingsOf(check)
        local settings = {}
        for key, value in pairs(options.settings and options.settings[check.name] or {}) do
            settings[key] = value
        end
        for key, value in pairs(args) do
            settings[key] = value
        end
        if check.name == "optional-access" then
            settings.report = args.optional_report or args.report
        elseif check.name == "use-after-move" then
            settings.report = args.move_report or args.report
        end
        return settings
    end
    local maySkip = cleanFiles.allowed(args)

    -- Only files some check reads are parsed; symbol files and discovered includes only inform lookup.
    local sources
    if needs.flow and args.discover == "includes" then
        sources = { targets = used, discover = "includes" }
    else
        sources = table.move(used, 1, #used, 1, {})
        if args.symbols then
            local directories = split(args.symbols, ":")
            for index, directory in ipairs(directories) do
                directories[index] = vibe.files.absolute(directory)
            end
            local symbols, symbolError = findFiles(table.concat(directories, ":"))
            if not symbols then vibe.log.fatal(symbolError) end
            -- Findings must name the files as the caller did, and files are merged in the order of their names.
            local named = {}
            for _, file in ipairs(used) do
                named[vibe.files.absolute(file)] = true
            end
            local here = used[1]:sub(1, 1) ~= "/" and vibe.files.absolute(".") .. "/" or ""
            for _, symbol in ipairs(symbols) do
                if not named[symbol] then
                    sources[#sources + 1] = symbol:sub(1, #here) == here and symbol:sub(#here + 1) or symbol
                end
            end
            -- The order is part of what identifies a relic, so it must not depend on which files are checked.
            table.sort(sources)
        end
    end
    local result = vibe.project(sources, {
        documentation = needs.documentation,
        distributeGroupDocs = needs.groupDocs,
        trees = not maySkip and needs.tree and sortedUnique(treeFiles) or false,
    })
    if result:has_error() then vibe.log.fatal(result:error()) end
    local project = result:value()

    -- What each check is responsible for, and which of it has to be checked now.
    local record = cleanFiles.new(project, { bundledDir, projectDir })
    local entryOf = {}
    for _, check in ipairs(enabled) do
        entryOf[check.name] = record.add(check.name, check.scope, targetsOf[check.name], settingsOf(check))
    end
    local nolintEntry = record.add("nolint", "file", used, {})
    if maySkip then
        record.select()
        local toParse = {}
        for _, check in ipairs(enabled) do
            local files = check.tree and entryOf[check.name].unchecked or {}
            table.move(files, 1, #files, #toParse + 1, toParse)
        end
        project:parse(sortedUnique(toParse))
    end

    local suppressionRules, suppressionIssues = {}, {}
    local function suppressed(file, line, check)
        if not suppressionRules[file] then
            suppressionRules[file], suppressionIssues[file] = nolint.parse(project:source(file))
        end
        return nolint.suppressed(suppressionRules[file], line, check)
    end

    local found = false
    for _, check in ipairs(enabled) do
        local entry = entryOf[check.name]
        local targets, dirty = entry.unchecked, entry.dirty
        local targetSet = {}
        for _, target in ipairs(targets) do
            targetSet[target] = true
        end
        if #entry.targets == 0 then
            vibe.log.debug(("%s: every file is ignored"):format(check.name))
        elseif #targets == 0 then
            vibe.log.debug(("%s: every file is known to be clean"):format(check.name))
        else
            vibe.log.debug(("%s: checking %d of %d file(s)"):format(check.name, #targets, #entry.targets))
            local plugin = dofile(check.path)
            local originalAddFixit = vibe.fixits.add
            vibe.fixits.add = function(fix)
                for _, edit in ipairs(fix.edits or {}) do
                    if edit.file and edit.startByte then
                        local prefix = project:source(edit.file):sub(1, edit.startByte)
                        local _, lines = prefix:gsub("\n", "")
                        if suppressed(edit.file, lines + 1, check.name) then return end
                    end
                end
                for _, edit in ipairs(fix.edits or {}) do
                    dirty[edit.file or ""] = true
                end
                return originalAddFixit(fix)
            end
            local originalAddFinding = vibe.findings.add
            vibe.findings.add = function(finding)
                dirty[finding.file or ""] = true
                return originalAddFinding(finding)
            end
            local started = vibe.monotonicSeconds()
            local ok, result = pcall(plugin.run, {
                args = settingsOf(check),
                targets = targets,
                targetSet = targetSet,
                project = project,
                declarations = function() return declarations(project, targets) end,
                baseDir = check.baseDir,
            })
            vibe.profile.add("check: " .. check.name, vibe.monotonicSeconds() - started)
            if ok and type(result) == "table" then found = emit(check, result, suppressed) or found end
            vibe.fixits.add, vibe.findings.add = originalAddFixit, originalAddFinding
            if not ok then error(result) end
            if result == false then
                found = true
                entry.failed = true
            end
        end
    end
    for _, file in ipairs(nolintEntry.unchecked) do
        if not suppressionRules[file] then
            suppressionRules[file], suppressionIssues[file] = nolint.parse(project:source(file))
        end
        for _, issue in ipairs(suppressionIssues[file]) do
            vibe.findings.add({ file = file, line = issue.line, rule = "nolint", message = issue.message })
            nolintEntry.dirty[file] = true
            found = true
        end
    end
    if maySkip then record.save() end
    local count = maySkip and record.count()
    local skipped = count and count < #used and ("; %d were clean before"):format(#used - count) or ""
    vibe.log.info(("Ran %d check(s) on %d files%s"):format(#enabled, #used, skipped))
    return not found
end

return M
