-- Report broken documentation comments in C++ sources.
-- Usage: vibe cast lint-doc paths=src
-- Runs the same check as `vibe cast lint checks=doc`.
assert(vibe, "Vibe Lua API is unavailable")
return assert(loadfile(vibe.spellDir .. "/lint.lua"))("doc")
