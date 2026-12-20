-- Report threads, futures, and thread pools that bypass the shared stdexec execution context.
-- Usage: vibe cast lint-raw-concurrency paths=src[:tests]
-- Runs the same check as `vibe cast lint checks=raw-concurrency`.
assert(vibe, "Vibe Lua API is unavailable")
return dofile(vibe.spellDir .. "/lib/local_lint.lua")("raw-concurrency")
