-- Vibe's source dependency levels, from low-level data to the CLI.
-- Usage: vibe cast architecture paths=src root=. rules=.spells/architecture-rules.lua
local modules = {
    { "src/core/", "core" },
    { "src/util/", "util" },
    { "src/analysis/", "analysis" },
    { "src/parse/", "analysis" },
    { "src/context/", "analysis" },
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
        analysis = 3,
        render = 4,
        lua = 5,
        app = 6,
        cli = 7,
        tests = 8,
    },
}
