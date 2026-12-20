-- Report model members that the serializers never read, so spells and templates cannot see them.
-- Usage: vibe cast lint-schema-coverage paths=src [schema_root=::ns::Root] [schema_files=a.hpp:b.cpp]
-- Runs the same check as `vibe cast lint checks=schema-coverage`.
assert(vibe, "Vibe Lua API is unavailable")
return dofile(vibe.spellDir .. "/lib/local_lint.lua")("schema-coverage")
