-- Run selected C++ lint checks over one shared project.
-- Usage: vibe cast lint paths=src [checks=*:-name] [symbols=include:src] [files=list.txt] [exclude=third_party]
--        [clean=check] to check files again that were clean before and have not changed
-- Project checks are discovered under <root>/.spells/lib/lint_checks/.
assert(vibe, "Vibe Lua API is unavailable")
local selection = ...
local root = (vibe.args or {}).root or vibe.root or "."
local configFile = loadfile(root .. "/.spells/lint-config.lua")
local config = configFile and configFile() or {}
if type(config) ~= "table" then vibe.log.fatal(".spells/lint-config.lua must return a table") end
config.checks = selection
return assert(loadfile(vibe.spellDir .. "/lib/lint_runner.lua"))(vibe.spellDir).run(config)
