-- Remembers which files are clean, so that the lint runner only checks files that can have findings now.
--
-- A check says with `scope` what its findings in a file depend on:
--   "file"          the path and text of this file alone
--   "declarations"  also the declarations that the file refers to, such as the types of its variables
-- The code and the settings of a check always count. A check without a scope always runs on all its files.
local M = {}
local scopes = { file = true, declarations = true }

-- Settings that only select files and checks.
local selections = { checks = true, files = true, exclude = true, ignores = true, root = true, fix = true }
-- Settings that ask for output about clean files too.
local reports = { "report", "optional_report", "move_report", "show_checked" }

-- Why a check has an invalid scope, or nil.
function M.problem(check)
    if check.scope == nil or scopes[check.scope] then return nil end
    return ("%s: scope must be \"file\" or \"declarations\""):format(check.name)
end

-- Whether this run may skip clean files.
function M.allowed(args)
    if args.clean == "check" then return false end
    for _, name in ipairs(reports) do
        if args[name] then return false end
    end
    return true
end

-- The text of every Lua file that a check can load, since any of them can change its findings. A project without
-- spells has no directory for them.
local function code(directories)
    local paths, parts = {}, {}
    for _, directory in ipairs(directories) do
        local found = vibe.files.find({ directory }, { ".*\\.lua$" })
        local files = found:has_error() and {} or found:value()
        table.sort(files)
        table.move(files, 1, #files, #paths + 1, paths)
    end
    for index, path in ipairs(paths) do
        local text = vibe.files.read(path)
        if text:has_error() then return nil end
        parts[index] = text:value()
    end
    return table.concat(parts, "\0")
end

-- Starts a record of the files each check is responsible for. `directories` hold the code of all checks.
function M.new(project, directories)
    local self = { project = project, entries = {} }
    local source = code(directories)

    -- Adds a check of targets with its settings. Without a scope, all of them have to be checked.
    function self.add(name, scope, targets, settings)
        local entry = { name = name, targets = targets, unchecked = targets, dirty = {} }
        if scope and source then
            local parts = {}
            for key, value in pairs(settings) do
                if not selections[key] then parts[#parts + 1] = key .. "=" .. tostring(value) end
            end
            table.sort(parts)
            table.insert(parts, 1, name)
            parts[#parts + 1] = source
            entry.request = {
                check = table.concat(parts, "\0"),
                files = targets,
                declarations = scope == "declarations",
            }
        end
        self.entries[#self.entries + 1] = entry
        return entry
    end

    -- Sets `unchecked` of each added check to the files it has to check.
    function self.select()
        local known, requests = {}, {}
        for _, entry in ipairs(self.entries) do
            if entry.request then
                known[#known + 1] = entry
                requests[#requests + 1] = entry.request
            end
        end
        local unchecked = #requests > 0 and project:findUnchecked(requests) or nil
        for index, entry in ipairs(known) do
            if unchecked then
                entry.unchecked = unchecked[index]
            else
                entry.request = nil
            end
        end
    end

    -- How many files the checks with a scope have to check, or nil when nothing is remembered.
    function self.count()
        local seen, count
        for _, entry in ipairs(self.entries) do
            if entry.request then
                seen, count = seen or {}, count or 0
                for _, file in ipairs(entry.unchecked) do
                    if not seen[file] then
                        seen[file], count = true, count + 1
                    end
                end
            end
        end
        return count
    end

    -- Saves which files turned out to be clean: those without a finding or fixit, if the check did not fail.
    function self.save()
        local requests = {}
        for _, entry in ipairs(self.entries) do
            if entry.request and not entry.failed then
                local checked, files = {}, {}
                for _, file in ipairs(entry.unchecked) do
                    checked[file] = true
                end
                -- A finding in a file that was not checked cannot be found again by checking that file.
                local isComplete = true
                for file in pairs(entry.dirty) do
                    isComplete = isComplete and checked[file] == true
                end
                for _, file in ipairs(entry.targets) do
                    if not entry.dirty[file] and (isComplete or not checked[file]) then files[#files + 1] = file end
                end
                requests[#requests + 1] = {
                    check = entry.request.check,
                    files = files,
                    declarations = entry.request.declarations,
                }
            end
        end
        if #requests == 0 then return end
        local saved = project:rememberClean(requests)
        if saved:has_error() then vibe.log.debug("Cannot remember clean files: " .. saved:error()) end
    end

    return self
end

return M
