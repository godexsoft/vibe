-- Suggest explicit has_value() checks for std::optional and std::expected in if conditions.
-- Usage: vibe cast prefer-has-value paths=src [symbols=include:src] [files=list.txt] [fix=preview|apply]
-- Runs the same check as `vibe cast lint checks=prefer-has-value`.
assert(vibe, "Vibe Lua API is unavailable")
return dofile(vibe.spellDir .. "/lib/local_lint.lua")("prefer-has-value")
