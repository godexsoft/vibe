-- Suggest named kConstants for unexplained string and numeric literals.
-- Usage: vibe cast lint-magic-literals paths=src[:include]
-- Runs the same check as `vibe cast lint checks=magic-literals`.
assert(vibe, "Vibe Lua API is unavailable")
return dofile(vibe.spellDir .. "/lib/local_lint.lua")("magic-literals")
