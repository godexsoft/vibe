-- Vibe's source dependency levels, from low-level data to the CLI.
-- Usage: vibe cast architecture paths=src root=. rules=.spells/architecture-rules.lua
local modules = {
    { "src/core/", "core" },
    { "src/util/", "util" },
    { "src/analysis/", "analysis" },
    { "src/parse/", "analysis" },
    { "src/context/", "analysis" },
    { "src/relic/", "relic" },
    { "src/live/", "live" },
    { "src/render/", "render" },
    { "src/lua/", "lua" },
    { "src/app/", "app" },
    { "src/main.cpp", "cli" },
    { "tests/", "tests" },
}
return {
    modules = modules,
    strict_modules = true,
    private = true,
    -- Unit tests reach into the detail headers they test.
    relaxed_sources = "tests",
    -- A module may include modules on its own level or below.
    levels = {
        core = 1,
        util = 2,
        live = 3,
        relic = 4,
        analysis = 5,
        render = 6,
        lua = 7,
        app = 8,
        cli = 9,
        tests = 10,
    },
}
