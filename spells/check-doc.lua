-- Audit public API documentation coverage in C++ headers.
-- Usage: vibe cast check-doc paths=src [public_paths=include]
-- Implementation files are scanned to merge their documentation into the headers' declarations.
-- Runs the same check as `vibe cast lint checks=doc-coverage`.
assert(vibe, "Vibe Lua API is unavailable")
return assert(loadfile(vibe.spellDir .. "/lint.lua"))("doc-coverage")
