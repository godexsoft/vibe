-- Rules for linting Vibe itself. Other projects can supply their own file.
return {
    paths = "src:tests:fuzz",
    ignores = {
        { paths = { "tests/fixtures" }, checks = { "*" } },
        { paths = { "fuzz/corpus", "fuzz/regressions" }, checks = { "*" } },
        { paths = { "tests" }, checks = { "magic-literals" } },
        { paths = { "src/core/execution.hpp", "src/core/execution.cpp" }, checks = { "raw-concurrency" } },
    },
    settings = {
        -- Tests check optionals with assertion macros before dereferencing them.
        ["optional-access"] = { check_macros = "expect,EXPECT_TRUE,ASSERT_TRUE,assert,ASSERT,CHECK,REQUIRE" },
        ["schema-coverage"] = { schema_root = "::vibe::Context", schema_files = "src/render/context_schema.hpp" },
    },
}
