-- Browse C++ symbols in a full-screen terminal interface and open the chosen one in your editor.
-- Usage: vibe cast symbol-browser [paths=src:include] [query=text]
-- Type to filter, use the arrow keys to choose, Enter to open, Esc to leave. Without a terminal,
-- or with query= given, it prints the matching symbols instead.
-- Click a row to select it, click it again to open it, or use the mouse wheel to move through the list.
assert(vibe, "Vibe Lua API is unavailable")

local args = vibe.args or {}
local tui = vibe.tui
local inputs = args.paths or "src"
local directories = {}
for directory in inputs:gmatch("[^:]+") do
    directories[#directories + 1] = directory
end
assert(#directories > 0, "paths must contain a directory")

local files = vibe.findFiles(directories, { ".*\\.(h|hh|hpp|hxx|ipp|cpp|cc|cxx)$" }):value()
assert(#files > 0, "No C++ files found in paths")
vibe.status("Symbol browser", string.format("Parsing %d files", #files))
local entries = dofile(vibe.spellDir .. "/lib/symbols.lua").collect(vibe.processSources(files):value())
for _, entry in ipairs(entries) do
    entry.search = entry.name:lower()
end

-- Drawing thousands of rows on every key press is slow and shows nothing more on screen.
local kMaxShown = 500
local kKindColors = {
    namespace = "gray",
    class = "cyan",
    struct = "cyan",
    union = "cyan",
    concept = "magenta",
    enum = "yellow",
    alias = "blue",
    variable = "green",
    macro = "red",
    module = "gray",
    ["function"] = "green",
    method = "green",
}

-- The entries whose name contains every space-separated word of the query, ignoring case.
local function matching(query)
    local words = {}
    for word in query:lower():gmatch("%S+") do
        words[#words + 1] = word
    end

    local found = {}
    for _, entry in ipairs(entries) do
        local all = true
        for _, word in ipairs(words) do
            if not entry.search:find(word, 1, true) then
                all = false
                break
            end
        end
        if all then found[#found + 1] = entry end
    end
    return found
end

local function location(entry) return entry.file .. ":" .. entry.line end

-- Without a terminal, or with query= given, print the matches like symbol-jump's index.
if args.query or not vibe.isInteractive() then
    for _, entry in ipairs(matching(args.query or "")) do
        io.write(entry.tsv, "\n")
    end
    return true
end

-- The interface state: the query, its matches, and the selected row.
local model = { query = "", matches = matching(""), selected = 1 }

local function row(entry)
    return tui.hbox({
        tui.text(string.format("%-9s", entry.kind), { color = kKindColors[entry.kind] or "gray" }),
        tui.text(entry.name),
        tui.filler(),
        tui.text(" " .. location(entry), { dim = true }),
    })
end

local function view(state)
    local rows = {}
    local capacity = math.max(1, tui.size().height - 6)
    local count = math.min(#state.matches, kMaxShown)
    local first = math.max(1, math.min(state.selected - capacity // 2, count - capacity + 1))
    for index = first, math.min(count, first + capacity - 1) do
        rows[#rows + 1] = row(state.matches[index])
    end
    state.first, state.visible = first, #rows
    local shown = #state.matches > kMaxShown and string.format("first %d of %d", kMaxShown, #state.matches)
        or string.format("%d of %d", #state.matches, #entries)

    return tui.window(
        " Symbols ",
        tui.vbox({
            tui.hbox({
                tui.text("› ", { bold = true, color = "cyan" }),
                tui.input({ value = state.query, placeholder = "type to filter by name" }),
            }),
            tui.separator(),
            tui.list({ items = rows, selected = state.selected - first + 1, style = { flex = true } }),
            tui.separator(),
            tui.hbox({
                tui.text(shown, { dim = true }),
                tui.filler(),
                tui.text("↑↓ / wheel move · click select · ⏎ / click again open · esc leave", { dim = true }),
            }),
        })
    )
end

-- Keep the selection on a shown row after the matches change.
local function clamp(state) state.selected = math.max(1, math.min(state.selected, math.min(#state.matches, kMaxShown))) end

local function update(state, event)
    local key = event.key
    local page = 10
    if key == "mouse" then
        if event.button == "wheel_up" or event.button == "wheel_down" then
            state.selected = state.selected + (event.button == "wheel_up" and -3 or 3)
            clamp(state)
        elseif
            event.button == "left"
            and event.motion == "pressed"
            and event.y >= 3
            and event.y < 3 + (state.visible or 0)
        then
            local index = (state.first or 1) + event.y - 3
            if index == state.selected then return tui.quit(state.matches[index]) end
            state.selected = index
        end
        return state
    end
    if key == "escape" then return tui.quit(nil) end
    if key == "enter" then return tui.quit(state.matches[state.selected]) end
    if key == "up" or key == "ctrl+p" then
        state.selected = state.selected - 1
    elseif key == "down" or key == "ctrl+n" then
        state.selected = state.selected + 1
    elseif key == "pageup" then
        state.selected = state.selected - page
    elseif key == "pagedown" then
        state.selected = state.selected + page
    elseif key == "home" then
        state.selected = 1
    elseif key == "end" then
        state.selected = math.huge
    elseif key == "backspace" then
        state.query = state.query:sub(1, -2)
        state.matches = matching(state.query)
    elseif event.character then
        state.query = state.query .. event.character
        state.matches = matching(state.query)
        state.selected = 1
    end
    clamp(state)
    return state
end

local chosen = tui.run({ model = model, view = view, update = update })
if not chosen then return true end

-- Open the editor on the chosen line; most terminal editors accept +LINE.
local editor = os.getenv("VISUAL") or os.getenv("EDITOR") or "vi"
local quoted = "'" .. chosen.file:gsub("'", "'\\''") .. "'"
vibe.message("info", string.format("Opening %s in %s", location(chosen), editor))
os.execute(string.format("%s +%d %s", editor, chosen.line, quoted))
return true
