-- Emit a symbol index as TSV for fzf and other terminal tools.
-- Usage: vibe cast symbol-jump [paths=src]
-- Pass paths= with colon-separated source directories (default: src).
assert(vibe, "Vibe Lua API is unavailable")

local inputs = (vibe.args or {}).paths or "src"
local directories = {}
for directory in inputs:gmatch("[^:]+") do
    directories[#directories + 1] = directory
end
assert(#directories > 0, "paths must contain a directory")

local files = vibe.findFiles(directories, { ".*\\.(h|hh|hpp|hxx|ipp|cpp|cc|cxx)$" }):value()
assert(#files > 0, "No C++ files found in paths")
vibe.status("Symbol jump", string.format("Parsing %d files", #files))
local context = vibe.processSources(files):value()

local entries = dofile(vibe.spellDir .. "/lib/symbols.lua").collect(context)
for _, entry in ipairs(entries) do
    io.write(entry.tsv, "\n")
end
vibe.message("info", string.format("Indexed %d symbol locations", #entries))
return true
