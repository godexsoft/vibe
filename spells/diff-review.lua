-- Review the current git diff in a terminal interface with lint findings shown under the changed code.
-- Usage: vibe cast diff-review [base=REF] [view=diff|lens|fixits] [checks=*:-name] [symbols=src]
-- Like git diff, it shows unstaged changes and untracked files, lints the changed C++ files with the lint spell,
-- and shows each finding under its line in the new version. s stages the hunk under the cursor and S its whole
-- file; untracked files are staged whole. base=REF diffs the working tree against REF instead, without staging.
-- v or tab toggles to the lens: the working tree around every change since HEAD, staged (+) or not (~), and around
-- every finding in the changed files, as it would be committed. f opens grouped fix previews. In that view,
-- space selects a fix, a selects all, and Enter applies the selected fixes, then lints again and lists the fixes
-- that remain; a rejected selection, such as two fixes that overlap, writes nothing and is reported in place.
-- ←/→ (or n/N) jump between findings or fixes, ]/[ between files, r re-runs, q leaves.
-- Click a row to select it; click a selected fix again to toggle it. The mouse wheel moves through rows.
-- Without a terminal it prints the chosen view instead.
assert(vibe, "Vibe Lua API is unavailable")

local args = vibe.args or {}
local tui = vibe.tui
-- Without a base the diff is the unstaged one, whose hunks can be staged.
local base = args.base
local initialMode = (args.view == "result" or args.view == "findings") and "lens" or args.view or "diff"
if initialMode ~= "diff" and initialMode ~= "lens" and initialMode ~= "fixits" then
    vibe.fatal("view must be diff, lens, or fixits")
end
if args.fix ~= nil then vibe.fatal("diff-review applies selected fixes from the fixits view; omit fix=...") end
-- Lines of code shown on each side of a change or finding in the lens.
local kContext = 5
local cppExtensions = { h = true, hh = true, hpp = true, hxx = true, ipp = true, cpp = true, cc = true, cxx = true }

local function shellQuote(text) return "'" .. text:gsub("'", "'\\''") .. "'" end

local function readCommand(command)
    local pipe, problem = io.popen(command .. " 2>&1")
    if not pipe then error(problem or "Could not run " .. command, 0) end
    local output = pipe:read("a")
    local ok = pipe:close()
    if not ok then error(command .. " failed:\n" .. output, 0) end
    return output
end

local rootOk, repositoryRoot = pcall(readCommand, "git rev-parse --show-toplevel")
if not rootOk then vibe.fatal(repositoryRoot) end
repositoryRoot = repositoryRoot:gsub("%s+$", "")
-- Diff paths are relative to the current directory (git diff --relative); fix paths are made to match them.
local prefixOk, prefix = pcall(readCommand, "git rev-parse --show-prefix")
if not prefixOk then vibe.fatal(prefix) end
local currentDirectory = repositoryRoot .. "/" .. prefix:gsub("%s+$", "")

-- The file's lines without their terminators, or nil when it cannot be read or is binary.
local function readLines(path)
    local handle = io.open(path, "rb")
    if not handle then return nil end
    local content = handle:read("a")
    handle:close()
    if not content or content:find("\0", 1, true) then return nil end
    local lines = {}
    for text in content:gmatch("([^\n]*)\n?") do
        lines[#lines + 1] = text
    end
    if #lines > 0 and lines[#lines] == "" then lines[#lines] = nil end
    return lines
end

-- Files in git diff order, each with hunks of { kind = " " | "+" | "-", old, new, text } lines. A removed line
-- records in `before` the new line it would have preceded. Each file keeps its header lines and each hunk its raw
-- lines, so one hunk can be staged as a patch of its own.
local function parseDiff(text)
    local files, file, oldLine, newLine = {}, nil, 0, 0
    for raw in (text .. "\n"):gmatch("(.-)\n") do
        local path = raw:match("^%+%+%+ b/(.*)$")
        local header = raw:match("^diff %-%-git ") or raw:match("^@@")
        if file and #file.hunks == 0 and not header then file.preamble[#file.preamble + 1] = raw end
        if file and #file.hunks > 0 and not header and raw ~= "" then
            local hunk = file.hunks[#file.hunks]
            hunk.raw[#hunk.raw + 1] = raw
        end
        if raw:match("^diff %-%-git ") then
            file = { hunks = {}, preamble = { raw } }
            files[#files + 1] = file
        elseif path and file then
            file.path = path
        elseif raw:match("^%+%+%+ /dev/null") and file then
            file.deleted = true
        elseif raw:match("^%-%-%- a/") and file then
            file.old_path = raw:match("^%-%-%- a/(.*)$")
        elseif raw:match("^@@") and file then
            local oldStart, newStart = raw:match("^@@ %-(%d+)[,%d]* %+(%d+)[,%d]* @@")
            oldLine, newLine = tonumber(oldStart), tonumber(newStart)
            file.hunks[#file.hunks + 1] = { header = raw, lines = {}, raw = { raw } }
        elseif file and #file.hunks > 0 then
            local kind, body = raw:sub(1, 1), raw:sub(2)
            local hunk = file.hunks[#file.hunks]
            if kind == "+" then
                hunk.lines[#hunk.lines + 1] = { kind = kind, new = newLine, text = body }
                newLine = newLine + 1
            elseif kind == "-" then
                hunk.lines[#hunk.lines + 1] = { kind = kind, old = oldLine, before = newLine, text = body }
                oldLine = oldLine + 1
            elseif kind == " " then
                hunk.lines[#hunk.lines + 1] = { kind = kind, old = oldLine, new = newLine, text = body }
                oldLine, newLine = oldLine + 1, newLine + 1
            end
        end
    end
    for _, entry in ipairs(files) do
        entry.path = entry.path or entry.old_path
    end
    return files
end

-- git diff leaves out untracked files, though a new file is often the change under review.
local function untrackedFiles()
    local files = {}
    for path in readCommand("git ls-files --others --exclude-standard"):gmatch("[^\n]+") do
        local content = readLines(path)
        if content then
            local lines = {}
            for number, text in ipairs(content) do
                lines[number] = { kind = "+", new = number, text = text }
            end
            local header = ("@@ -0,0 +1,%d @@ untracked"):format(#lines)
            files[#files + 1] = { path = path, untracked = true, hunks = { { header = header, lines = lines } } }
        end
    end
    return files
end

local function isCpp(path)
    local extension = path:match("%.([%w]+)$")
    return extension ~= nil and cppExtensions[extension] == true
end

local function stageFile(file) readCommand("git add -- " .. shellQuote(file.path)) end

-- A hunk of the unstaged diff applies to the index on its own, with its file's header lines.
local function stageHunk(file, hunk)
    if file.untracked then return stageFile(file) end
    local patch = os.tmpname()
    local handle, problem = io.open(patch, "w")
    if not handle then error(problem or "Could not write temporary patch", 0) end
    handle:write(table.concat(file.preamble, "\n"), "\n", table.concat(hunk.raw, "\n"), "\n")
    handle:close()
    local applied, problem = pcall(readCommand, "git apply --cached --whitespace=nowarn " .. shellQuote(patch))
    os.remove(patch)
    if not applied then error(problem, 0) end
end

-- Runs the lint spell on the given files and returns its warnings keyed by "file:line". The lint spell
-- registers findings, and some checks use vibe.message, so both are taken instead of printed; inside the
-- interface they would otherwise pile up until it ends.
local function lint(paths)
    local byLine, count = {}, 0
    if #paths == 0 then return byLine, count, nil end

    local list = os.tmpname()
    local handle, problem = io.open(list, "w")
    if not handle then error(problem or "Could not write temporary file list", 0) end
    handle:write(table.concat(paths, "\n"), "\n")
    handle:close()

    local message, status, fatal, files = vibe.message, vibe.status, vibe.fatal, args.files
    local reportedError
    local function keep(file, line, column, text)
        local key = file:gsub("^%./", "") .. ":" .. line
        byLine[key] = byLine[key] or {}
        table.insert(byLine[key], { column = column, text = text })
        count = count + 1
    end
    vibe.message = function(level, text)
        if level == "error" then
            reportedError = text
            return
        end
        if level ~= "warn" then return end
        local file, line, rest = text:match("^(.-):(%d+):(.*)$")
        if not file then return end
        local column, detail = rest:match("^(%d+):%s*(.*)$")
        keep(file, line, tonumber(column), detail or rest:match("^%s*(.*)"))
    end
    vibe.fatal = function(text)
        reportedError = text
        error(text, 0)
    end
    vibe.status = function() end
    args.files = list
    local ok, failure = pcall(dofile, vibe.spellDir .. "/lint.lua")
    vibe.message, vibe.status, vibe.fatal, args.files = message, status, fatal, files
    os.remove(list)
    for _, finding in ipairs(vibe.findings.list()) do
        keep(finding.file, finding.line, finding.column, finding.rule .. ": " .. finding.message)
    end
    vibe.findings.clear()
    return byLine, count, not ok and tostring(failure) or reportedError
end

local function expandTabs(text) return (text:gsub("\r$", ""):gsub("\t", "    ")) end

local styles = {
    ["+"] = { color = "green" },
    ["-"] = { color = "red" },
    [" "] = {},
}

local function fileRow(file, count)
    local header = file.path .. (file.deleted and " (deleted)" or "")
    if count > 0 then header = ("%s  ● %d finding(s)"):format(header, count) end
    return {
        kind = "file",
        path = file.path,
        anchor = file.path .. ":0",
        plain = "=== " .. header,
        element = tui.text(" " .. header .. " ", { bold = true, color = "white", background = "#303050" }),
    }
end

local function sectionRow(text)
    return { kind = "hunk", plain = text, element = tui.text(text, { color = "cyan", dim = true }) }
end

-- Appends one row per finding, with its marker at column indent + 1 so it sits under the code.
local function addFindings(rows, notes, indent, file, line)
    for _, note in ipairs(notes) do
        local where = note.column and ("col %d: "):format(note.column) or ""
        local text = ("%s└─ %s%s"):format((" "):rep(indent), where, note.text)
        rows[#rows + 1] = {
            kind = "finding",
            anchor = ("%s:%d"):format(file, line),
            plain = text,
            element = tui.text(text, { color = "yellow", bold = true }),
        }
    end
    return #notes
end

-- One row per file header, hunk header, diff line, and finding. Each row carries a plain form for output
-- without a terminal, an element for the interface, and an anchor naming its line in the new version so a
-- view switch can keep the same file and line.
local function diffRows(files, findings)
    local rows, shown = {}, 0
    for _, file in ipairs(files) do
        local count = 0
        for _, hunk in ipairs(file.hunks) do
            for _, line in ipairs(hunk.lines) do
                local notes = line.new and not file.deleted and findings[file.path .. ":" .. line.new]
                count = count + (notes and #notes or 0)
            end
        end
        rows[#rows + 1] = fileRow(file, count)
        rows[#rows].stage = { file = file }
        for _, hunk in ipairs(file.hunks) do
            local firstRow = #rows + 1
            rows[#rows + 1] = sectionRow(hunk.header)
            for _, line in ipairs(hunk.lines) do
                local notes = line.new and not file.deleted and findings[file.path .. ":" .. line.new] or {}
                local gutter = ("%5s %5s %s"):format(line.old or "", line.new or "", #notes > 0 and "●" or " ")
                local body = line.kind .. expandTabs(line.text)
                rows[#rows + 1] = {
                    kind = "line",
                    removal = line.kind == "-",
                    anchor = ("%s:%d"):format(file.path, line.new or line.before),
                    plain = gutter .. " " .. body,
                    element = tui.hbox({
                        tui.text(gutter .. " ", { dim = #notes == 0, color = #notes > 0 and "yellow" or nil }),
                        tui.text(body, styles[line.kind]),
                    }),
                }
                shown = shown + addFindings(rows, notes, 11, file.path, line.new)
            end
            for index = firstRow, #rows do
                rows[index].stage = { file = file, hunk = hunk }
            end
        end
    end
    return rows, shown
end

-- New-version line numbers each file's diff adds.
local function addedLines(files)
    local byPath = {}
    for _, file in ipairs(files) do
        local added = {}
        for _, hunk in ipairs(file.hunks) do
            for _, line in ipairs(hunk.lines) do
                if line.kind == "+" then added[line.new] = true end
            end
        end
        byPath[file.path] = added
    end
    return byPath
end

-- The working tree as it would be committed: kContext lines around every change against HEAD (or the base), staged
-- or not, and around every finding, with overlapping ranges merged. Changed lines are marked staged or unstaged,
-- and removed lines collapse into a marker where they used to be.
local function lensRows(files, unstaged, findings)
    local rows, shown = {}, 0
    local pending = base == nil and addedLines(unstaged) or {}
    for _, file in ipairs(files) do
        local lines = not file.deleted and readLines(file.path) or nil
        if file.deleted then rows[#rows + 1] = fileRow(file, 0) end
        if lines then
            local added, removed, wanted, count = {}, {}, {}, 0
            for _, hunk in ipairs(file.hunks) do
                for _, line in ipairs(hunk.lines) do
                    if line.kind == "+" then
                        added[line.new] = true
                        wanted[#wanted + 1] = line.new
                    elseif line.kind == "-" then
                        removed[line.before] = (removed[line.before] or 0) + 1
                        wanted[#wanted + 1] = line.before
                    end
                end
            end
            for key, notes in pairs(findings) do
                local path, number = key:match("^(.*):(%d+)$")
                if path == file.path then
                    wanted[#wanted + 1] = tonumber(number)
                    count = count + #notes
                end
            end
            table.sort(wanted)

            local ranges = {}
            for _, number in ipairs(wanted) do
                local range = { math.max(1, number - kContext), math.min(#lines, number + kContext) }
                local previous = ranges[#ranges]
                if previous and range[1] <= previous[2] + 1 then
                    previous[2] = math.max(previous[2], range[2])
                else
                    ranges[#ranges + 1] = range
                end
            end

            rows[#rows + 1] = fileRow(file, count)
            local function removalRow(number)
                local text = ("      ⋯ %d line(s) removed"):format(removed[number])
                rows[#rows + 1] = {
                    kind = "removed",
                    removal = true,
                    anchor = ("%s:%d"):format(file.path, number),
                    plain = text,
                    element = tui.text(text, { color = "red", dim = true }),
                }
            end

            local unstagedLines = pending[file.path] or {}
            for _, range in ipairs(ranges) do
                rows[#rows + 1] = sectionRow(("@@ lines %d-%d"):format(range[1], range[2]))
                for number = range[1], range[2] do
                    if removed[number] then removalRow(number) end
                    local notes = findings[file.path .. ":" .. number] or {}
                    local body = expandTabs(lines[number] or "")
                    local dot = #notes > 0 and "●" or " "
                    local numberStyle = { dim = #notes == 0, color = #notes > 0 and "yellow" or nil }
                    local isUnstaged = base == nil and (file.untracked or unstagedLines[number])
                    local mark = not added[number] and " " or isUnstaged and "~" or "+"
                    rows[#rows + 1] = {
                        kind = "line",
                        anchor = ("%s:%d"):format(file.path, number),
                        plain = ("%5d %s%s %s"):format(number, dot, mark, body),
                        element = tui.hbox({
                            tui.text(("%5d "):format(number), numberStyle),
                            tui.text(dot, { color = "yellow" }),
                            tui.text(added[number] and "▎" or " ", { color = isUnstaged and "magenta" or "green" }),
                            tui.text(" " .. body),
                        }),
                    }
                    shown = shown + addFindings(rows, notes, 6, file.path, number)
                end
                if range[2] == #lines and removed[#lines + 1] then removalRow(#lines + 1) end
            end
        end
    end
    return rows, shown
end

-- A fix is one selectable unit even when it contains edits in several files.
local function fixRows(fixes, selected)
    local rows, currentFile = {}, nil
    local sources = {}
    local function displayPath(path)
        local directory = currentDirectory:gsub("/?$", "/")
        return path:sub(1, #directory) == directory and path:sub(#directory + 1) or path
    end
    for _, fix in ipairs(fixes) do
        local primary = fix.edits[1]
        local path = primary.file
        if path ~= currentFile then
            rows[#rows + 1] = fileRow({ path = displayPath(path) }, 0)
            currentFile = path
        end
        local source = sources[path]
        if not source then
            source = vibe.readFile(path):value()
            sources[path] = source
        end
        local line = select(2, source:sub(1, primary.startByte):gsub("\n", "")) + 1
        local checked = selected[fix.id] and "[x]" or "[ ]"
        local label = ("%s %s · %s:%d"):format(checked, fix.title, displayPath(path), line)
        rows[#rows + 1] = {
            kind = "fix",
            fix_id = fix.id,
            anchor = ("%s:%d"):format(displayPath(path), line),
            plain = label,
            element = tui.text(label, { color = selected[fix.id] and "green" or "yellow", bold = true }),
        }
        for _, edit in ipairs(fix.edits) do
            source = sources[edit.file]
            if not source then
                source = vibe.readFile(edit.file):value()
                sources[edit.file] = source
            end
            local editLine = select(2, source:sub(1, edit.startByte):gsub("\n", "")) + 1
            local header = ("  @@ %s:%d · bytes %d-%d"):format(
                displayPath(edit.file),
                editLine,
                edit.startByte,
                edit.endByte
            )
            rows[#rows + 1] = {
                kind = "hunk",
                fix_id = fix.id,
                plain = header,
                element = tui.text(header, { color = "cyan", dim = true }),
            }
            local lineStart = source:sub(1, edit.startByte):match(".*()\n") or 0
            local lineEnd = source:find("\n", edit.endByte + 1, true) or #source
            local before = source:sub(lineStart + 1, lineEnd)
            local after = before:sub(1, edit.startByte - lineStart)
                .. edit.text
                .. before:sub(edit.endByte - lineStart + 1)
            local function addPreview(prefix, content, color)
                if content == "" then return end
                local normalized = content:gsub("\r\n", "\n"):gsub("\n$", "")
                for text in (normalized .. "\n"):gmatch("(.-)\n") do
                    local shown = "  " .. prefix .. " " .. (text == "" and "(blank line)" or expandTabs(text))
                    rows[#rows + 1] = {
                        kind = "line",
                        fix_id = fix.id,
                        plain = shown,
                        element = tui.text(shown, { color = color }),
                    }
                end
            end
            addPreview("-", before, "red")
            addPreview("+", after, "green")
        end
    end
    return rows
end

-- Records on every row the file it belongs to and that file's position, for the header that names it.
local function tagFiles(rows)
    local path, number = nil, 0
    for _, row in ipairs(rows) do
        if row.kind == "file" then
            path, number = row.path, number + 1
        end
        row.file, row.file_number = path, number
    end
    return rows, number
end

local function firstFinding(rows)
    for index, row in ipairs(rows) do
        if row.kind == "finding" then return math.max(1, index - 1) end
    end
    return 1
end

-- The lens compares the working tree with the base, or with HEAD; a repository without commits has the empty tree.
local function lensBase()
    if base then return base end
    local ok = pcall(readCommand, "git rev-parse --verify -q HEAD")
    return ok and "HEAD" or readCommand("git hash-object -t tree /dev/null"):gsub("%s+$", "")
end

local function changedFiles(against)
    local files = parseDiff(
        readCommand(
            "git diff --no-color --no-ext-diff --relative " .. (against and shellQuote(against) .. " " or "") .. "--"
        )
    )
    for _, file in ipairs(untrackedFiles()) do
        files[#files + 1] = file
    end
    return files
end

local function collect()
    vibe.clearFixits()
    local files = changedFiles(base)
    local lensFiles = base and files or changedFiles(lensBase())
    local targets, seen = {}, {}
    for _, list in ipairs({ lensFiles, files }) do
        for _, file in ipairs(list) do
            if not file.deleted and isCpp(file.path) and not seen[file.path] then
                seen[file.path] = true
                targets[#targets + 1] = file.path
            end
        end
    end
    vibe.status("diff-review", ("Linting %d changed C++ file(s)"):format(#targets))
    local findings, total, failure = lint(targets)
    local fixes = vibe.fixits()
    table.sort(fixes, function(a, b)
        local left, right = a.edits[1], b.edits[1]
        if left.file ~= right.file then return left.file < right.file end
        return left.startByte < right.startByte
    end)
    local selected = {}
    local views = {}
    local function addView(mode, rows, shown, first)
        local tagged, fileCount = tagFiles(rows)
        views[mode] = { rows = tagged, shown = shown, selected = first or firstFinding(rows), fileCount = fileCount }
    end
    addView("diff", diffRows(files, findings))
    addView("lens", lensRows(lensFiles, files, findings))
    local rows = fixRows(fixes, selected)
    local first = 1
    for index, row in ipairs(rows) do
        if row.kind == "fix" then
            first = index
            break
        end
    end
    addView("fixits", rows, #fixes, first)
    return {
        targets = targets,
        views = views,
        total = total,
        failure = failure,
        fixes = fixes,
        accepted = selected,
    }
end

-- The model is the shared data plus the active view, whose rows and selection the keys act on.
local function activate(data, mode)
    local view = data.views[mode]
    data.mode, data.rows, data.shown, data.fileCount = mode, view.rows, view.shown, view.fileCount
    data.selected = view.selected
    return data
end

local collected, data = pcall(collect)
if not collected then vibe.fatal(tostring(data)) end
local model = activate(data, initialMode)

if not vibe.isInteractive() then
    for _, row in ipairs(model.rows) do
        io.write(row.plain, "\n")
    end
    if model.failure then vibe.message("error", "lint failed: " .. model.failure) end
    vibe.message("info", ("%d finding(s) shown; %d in the linted files overall"):format(model.shown, model.total))
    return model.shown == 0 and not model.failure
end

local function view(state)
    local items = {}
    local capacity = math.max(1, tui.size().height - 5 - (state.failure and 2 or 0) - (state.notice and 2 or 0))
    local first = math.max(1, math.min(state.selected - capacity // 2, #state.rows - capacity + 1))
    for index = first, math.min(#state.rows, first + capacity - 1) do
        items[#items + 1] = state.rows[index].element
    end
    state.first, state.visible = first, #items
    if #items == 0 then
        local empty = state.mode == "fixits" and "No fixes available"
            or base and "No changes against " .. base
            or state.mode == "lens" and "No changes against HEAD"
            or "No unstaged changes"
        items[1] = tui.text(empty, { dim = true })
    end

    local summary
    if state.mode == "fixits" then
        local accepted = 0
        for _, fix in ipairs(state.fixes) do
            if state.accepted[fix.id] then accepted = accepted + 1 end
        end
        summary = ("%d/%d fixes · %d findings"):format(accepted, #state.fixes, state.total)
    else
        local against = base and "vs " .. base or state.mode == "lens" and "vs HEAD" or "unstaged"
        summary = ("%s · %s · %d files linted · %d shown · %d total"):format(
            state.mode,
            against,
            #state.targets,
            state.shown,
            state.total
        )
    end
    local legend = {}
    if state.mode == "lens" and not base then
        legend = {
            tui.text("  ▎", { color = "green" }),
            tui.text("staged", { dim = true }),
            tui.text(" ▎", { color = "magenta" }),
            tui.text("unstaged", { dim = true }),
        }
    end
    local footer = { tui.text(summary, { dim = true }) }
    for _, item in ipairs(legend) do
        footer[#footer + 1] = item
    end
    for _, item in ipairs({
        tui.filler(),
        tui.text(
            state.mode == "fixits" and "click select/toggle · space toggle · a all · enter apply · f back · q quit"
                or (state.mode == "diff" and not base and "s/S stage hunk/file · " or "")
                    .. "click select · v view · f fixits · ←→ finding · ]/[ file · r rerun · q quit",
            { dim = true }
        ),
    }) do
        footer[#footer + 1] = item
    end
    local current = state.rows[state.selected]
    local location = {}
    if current and current.file then
        local line = current.kind ~= "file" and current.anchor and current.anchor:match(":(%d+)$")
        location = {
            tui.filler(),
            tui.text(current.file, { bold = true, color = "cyan" }),
            tui.text(line and (":" .. line) or "", { color = "cyan" }),
            tui.text((" · file %d/%d"):format(current.file_number, state.fileCount), { dim = true }),
        }
    end
    local body = {
        tui.hbox(location),
        tui.list({ items = items, selected = state.selected - first + 1, style = { flex = true } }),
    }
    if state.failure then
        body[#body + 1] = tui.separator()
        body[#body + 1] = tui.paragraph("lint failed: " .. state.failure, { color = "red" })
    end
    if state.notice then
        body[#body + 1] = tui.separator()
        body[#body + 1] = tui.paragraph(state.notice.text, { color = state.notice.color })
    end
    body[#body + 1] = tui.separator()
    body[#body + 1] = tui.hbox(footer)
    local title = state.mode == "fixits" and " Diff review: fixits "
        or state.mode == "diff" and " Diff review "
        or " Diff review: lens "
    return tui.window(title, tui.vbox(body))
end

-- The next row of the given kind after (step 1) or before (step -1) the selection, wrapping around.
local function jump(state, kind, step)
    local count = #state.rows
    for offset = 1, count do
        local index = (state.selected - 1 + offset * step) % count + 1
        if state.rows[index].kind == kind then
            state.selected = index
            return
        end
    end
end

-- The file and line under the selection: its row's anchor, the first line below a hunk header, or else the
-- nearest anchored row above, such as the fix a preview line belongs to.
local function selectionAnchor(state)
    local rows, index = state.rows, state.selected
    if not rows[index] then return nil end
    if rows[index].anchor then return rows[index].anchor end
    if rows[index].kind == "hunk" and rows[index + 1] and rows[index + 1].anchor then return rows[index + 1].anchor end
    for previous = index - 1, 1, -1 do
        if rows[previous].anchor then return rows[previous].anchor end
    end
    return nil
end

-- Selects the row for the anchor's line in the active view, or the closest line of the same file it shows; a code
-- line wins over a removal marker with the same number. Without rows for that file the view keeps its selection.
local function selectAnchor(state, anchor)
    local path, line = anchor:match("^(.*):(%d+)$")
    if not path then return end
    local best, bestScore = nil, nil
    for index, row in ipairs(state.rows) do
        local rowPath, rowLine = (row.anchor or ""):match("^(.*):(%d+)$")
        if rowPath == path then
            local score = math.abs(tonumber(rowLine) - tonumber(line)) * 2 + (row.removal and 1 or 0)
            if not bestScore or score < bestScore then
                best, bestScore = index, score
            end
        end
    end
    if best then state.selected = best end
end

local function switchTo(state, mode)
    local anchor = selectionAnchor(state)
    state.views[state.mode].selected = state.selected
    activate(state, mode)
    if anchor then selectAnchor(state, anchor) end
end

local function update(state, event)
    local key = event.key
    local page = 20
    local function refreshFixes()
        local view = state.views.fixits
        view.rows = tagFiles(fixRows(state.fixes, state.accepted))
        if state.mode == "fixits" then state.rows = view.rows end
    end
    local function selectedIds()
        local ids = {}
        for _, fix in ipairs(state.fixes) do
            if state.accepted[fix.id] then ids[#ids + 1] = fix.id end
        end
        return ids
    end
    -- A notice describes the last apply and lasts until the next key.
    state.notice = nil
    -- Fresh analysis replaces every view; keep where f returns to.
    local function reload(mode)
        local ok, data = pcall(collect)
        if not ok then
            state.notice = { text = tostring(data), color = "red" }
            return state
        end
        local fresh = activate(data, mode)
        fresh.previousMode = state.previousMode
        return fresh
    end
    if key == "mouse" then
        if event.button == "wheel_up" or event.button == "wheel_down" then
            state.selected =
                math.max(1, math.min(#state.rows, state.selected + (event.button == "wheel_up" and -3 or 3)))
            return state
        end
        if
            event.button == "left"
            and event.motion == "pressed"
            and event.y >= 2
            and event.y < 2 + (state.visible or 0)
        then
            local index = (state.first or 1) + event.y - 2
            if index == state.selected and state.mode == "fixits" then
                key = " "
            else
                state.selected = index
                return state
            end
        else
            return state
        end
    end
    if key == "escape" or key == "q" then return tui.quit(nil) end
    if key == "up" or key == "k" then
        state.selected = state.selected - 1
    elseif key == "down" or key == "j" then
        state.selected = state.selected + 1
    elseif key == "pageup" then
        state.selected = state.selected - page
    elseif key == "pagedown" or (key == " " and state.mode ~= "fixits") then
        state.selected = state.selected + page
    elseif key == " " and state.mode == "fixits" then
        local row = state.rows[state.selected]
        if row and row.fix_id then
            state.accepted[row.fix_id] = not state.accepted[row.fix_id]
            refreshFixes()
        end
    elseif key == "a" and state.mode == "fixits" then
        local all = #selectedIds() == #state.fixes
        for _, fix in ipairs(state.fixes) do
            state.accepted[fix.id] = not all
        end
        refreshFixes()
    elseif key == "enter" and state.mode == "fixits" then
        local ids = selectedIds()
        if #ids > 0 then
            local applied, problem = pcall(vibe.applyFixits, ids)
            if not applied then
                local reason = tostring(problem):gsub("^lua: error: ", "")
                state.notice = { text = "No fixes applied: " .. reason, color = "red" }
            else
                local fresh = reload("fixits")
                fresh.notice = { text = ("Applied %d fix-it(s)"):format(#ids), color = "green" }
                return fresh
            end
        end
    elseif (key == "s" or key == "S") and state.mode == "diff" then
        local row = state.rows[state.selected]
        local target = row and row.stage
        if base then
            state.notice = { text = "Staging works on the unstaged diff; run without base=", color = "yellow" }
        elseif target then
            local whole = key == "S" or not target.hunk
            local staged, problem = pcall(whole and stageFile or stageHunk, target.file, target.hunk)
            if not staged then
                state.notice = { text = "Not staged: " .. tostring(problem), color = "red" }
            else
                local position = state.selected
                local fresh = reload("diff")
                fresh.selected = math.max(1, math.min(position, #fresh.rows))
                local what = whole and "file" or "hunk in"
                fresh.notice = { text = ("Staged %s %s"):format(what, target.file.path), color = "green" }
                return fresh
            end
        end
    elseif key == "home" or key == "g" then
        state.selected = 1
    elseif key == "end" or key == "G" then
        state.selected = #state.rows
    elseif key == "right" or key == "n" then
        jump(state, state.mode == "fixits" and "fix" or "finding", 1)
    elseif key == "left" or key == "N" then
        jump(state, state.mode == "fixits" and "fix" or "finding", -1)
    elseif key == "]" then
        jump(state, "file", 1)
    elseif key == "[" then
        jump(state, "file", -1)
    elseif key == "v" or key == "tab" then
        switchTo(state, state.mode == "diff" and "lens" or "diff")
    elseif key == "f" then
        if state.mode == "fixits" then
            switchTo(state, state.previousMode or "diff")
        else
            state.previousMode = state.mode
            switchTo(state, "fixits")
        end
    elseif key == "r" then
        local anchor = selectionAnchor(state)
        local fresh = reload(state.mode)
        if anchor then selectAnchor(fresh, anchor) end
        return fresh
    end
    state.selected = math.max(1, math.min(state.selected, #state.rows))
    return state
end

tui.run({ model = model, view = view, update = update })
return true
