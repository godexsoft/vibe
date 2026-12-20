-- Check C++ layout, that functions returning bool are named like questions, and that string
-- concatenation chains use std::format.
-- Usage: vibe cast lint-code-layout paths=src [bool_prefixes=try,goto] [exclude=tests/fixtures]
-- Runs the same check as `vibe cast lint checks=code-layout:bool-names:string-format`.
assert(vibe, "Vibe Lua API is unavailable")
return dofile(vibe.spellDir .. "/lib/local_lint.lua")("code-layout:bool-names:string-format")
