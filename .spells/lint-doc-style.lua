-- Check doc comment layout and house style in C++ sources.
-- Usage: vibe cast lint-doc-style paths=src:include
-- Runs the same check as `vibe cast lint checks=doc-style`.
assert(vibe, "Vibe Lua API is unavailable")
return dofile(vibe.spellDir .. "/lib/local_lint.lua")("doc-style")
