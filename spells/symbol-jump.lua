-- Emit a symbol index as TSV for fzf and other terminal tools.
-- Usage: vibe cast symbol-jump [paths=src]
-- Pass paths= with colon-separated source directories (default: src).
assert(vibe, "Vibe Lua API is unavailable")

local codebase = dofile(vibe.spellDir .. "/lib/codebase.lua")
local files = codebase.files((vibe.args or {}).paths or "src")
vibe.status("Symbol jump", string.format("Parsing %d files", #files))
local processed = vibe.processSources(files)
if processed:has_error() then vibe.fatal(processed:error()) end
local context = processed:value()

local entries = dofile(vibe.spellDir .. "/lib/symbols.lua").collect(context)
for _, entry in ipairs(entries) do
    io.write(entry.tsv, "\n")
end
vibe.message("info", string.format("Indexed %d symbol locations", #entries))
return true
