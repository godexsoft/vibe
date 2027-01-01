#include "lua/finding_session.hpp"
#include "lua/fixit.hpp"
#include "render/finding.hpp"
#include "render/finding_report.hpp"
#include "temp_directory.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>  // IWYU pragma: keep
#include <nlohmann/json_fwd.hpp>
#include <sol/error.hpp>
#include <sol/state.hpp>
#include <sol/state_view.hpp>
#include <sol/table.hpp>

#include <cstddef>
#include <filesystem>
#include <format>
#include <fstream>
#include <optional>
#include <string>

namespace vibe::testing {
namespace {

class FindingTest : public ::testing::Test {
public:
    sol::table
    spec(std::string const& fields)
    {
        return lua_
            .script(std::format("return {{ file = 'a.cpp', line = 2, rule = 'rule', message = 'text', {} }}", fields));
    }

    void
    add(std::string const& fields)
    {
        session_.add(spec(fields), fixits_);
    }

    sol::table
    listed()
    {
        return session_.list(sol::state_view(lua_.lua_state()));
    }

protected:
    sol::state lua_;
    lua::FixitSession fixits_;
    lua::FindingSession session_;
};

TEST_F(FindingTest, ListsWhatWasRegistered)
{
    add("");
    add("column = 3, endLine = 4, endColumn = 1, severity = 'note', check = 'style'");
    auto const all = listed();
    ASSERT_EQ(all.size(), 2);

    sol::table const first = all[1];
    EXPECT_EQ(first.get<std::string>("file"), "a.cpp");
    EXPECT_EQ(first.get<std::size_t>("line"), 2);
    EXPECT_EQ(first.get<std::string>("rule"), "rule");
    EXPECT_EQ(first.get<std::string>("message"), "text");
    EXPECT_EQ(first.get<std::string>("severity"), "warning");
    for (auto const* const key : {"column", "endLine", "endColumn", "check", "fixit"})
        EXPECT_FALSE(first.get<sol::object>(key).valid()) << key;

    sol::table const second = all[2];
    EXPECT_EQ(second.get<std::size_t>("column"), 3);
    EXPECT_EQ(second.get<std::size_t>("endLine"), 4);
    EXPECT_EQ(second.get<std::size_t>("endColumn"), 1);
    EXPECT_EQ(second.get<std::string>("severity"), "note");
    EXPECT_EQ(second.get<std::string>("check"), "style");

    session_.clear();
    EXPECT_TRUE(listed().empty());
}

TEST_F(FindingTest, ConnectsAFindingWithItsFixit)
{
    TempDirectory const directory("finding_test");
    lua_["source"] = directory.createFile("a.cpp", "int a;\n").string();
    add("");
    add("fix = { title = 'fix', edits = { { file = source, startByte = 0, endByte = 3, text = 'long' } } }");
    ASSERT_EQ(fixits_.fixes().size(), 1);
    EXPECT_EQ(fixits_.fixes().front().title, "fix");

    sol::table const fixed = listed()[2];
    EXPECT_EQ(fixed.get<std::size_t>("fixit"), 1);
}

TEST_F(FindingTest, RejectsIncompleteAndImpossibleFindings)
{
    for (auto const* const fields :
         {"file = false",
          "line = false",
          "line = 0",
          "line = 1.5",
          "line = '2'",
          "rule = 1",
          "message = {}",
          "column = 0",
          "column = 'x'",
          "endColumn = 1",
          "endLine = 1",
          "column = 5, endLine = 2, endColumn = 4",
          "severity = 'fatal'",
          "severity = 1",
          "check = 1",
          "fix = true",
          "fix = { title = 'nothing', edits = {} }"})
        EXPECT_THROW(add(fields), sol::error) << fields;

    EXPECT_THROW(session_.add(lua_.create_table(), fixits_), sol::error);
    EXPECT_TRUE(listed().empty());
}

TEST_F(FindingTest, ReportsInOrderAndOnlyOnce)
{
    auto const at = [](std::string const& file, render::Position start, std::string const& rule) {
        return render::Finding{.file = file, .start = start, .rule = rule, .message = "text"};
    };
    ::testing::internal::CaptureStdout();
    ::testing::internal::CaptureStderr();
    render::report({
        at("b.cpp", {.line = 1}, "r"),
        at("a.cpp", {.line = 10}, "r"),
        at("a.cpp", {.line = 9, .column = 12}, "r"),
        at("a.cpp", {.line = 9, .column = 2}, "s"),
        at("a.cpp", {.line = 9, .column = 2}, "r"),
        at("a.cpp", {.line = 9}, "z"),
    });
    EXPECT_EQ(
        ::testing::internal::GetCapturedStdout(),
        "a.cpp:9: warning: text [z]\n"
        "a.cpp:9:2: warning: text [r]\n"
        "a.cpp:9:2: warning: text [s]\n"
        "a.cpp:9:12: warning: text [r]\n"
        "a.cpp:10: warning: text [r]\n"
        "b.cpp:1: warning: text [r]\n"
    );
    EXPECT_EQ(::testing::internal::GetCapturedStderr(), "info: 6 findings in 2 files\n");

    add("severity = 'error', check = 'rule'");
    add("line = 3, severity = 'note', check = 'check'");
    ::testing::internal::CaptureStdout();
    ::testing::internal::CaptureStderr();
    render::report(session_.take());
    render::report(session_.take());
    EXPECT_EQ(
        ::testing::internal::GetCapturedStdout(), "a.cpp:2: error: text [rule]\na.cpp:3: note: text [check/rule]\n"
    );
    EXPECT_EQ(::testing::internal::GetCapturedStderr(), "info: 2 findings in 1 file\n");
}

TEST_F(FindingTest, MarksTheSourceOnATerminal)
{
    TempDirectory const directory("finding_test");
    auto const file = (directory.root() / "a.cpp").string();
    {
        std::ofstream stream(file);
        stream << "\tf(\"\u00e4\", value);\r\n"
                  "first(\n"
                  "    second);\n";
    }
    auto const show = [&](render::Position start, std::optional<render::Position> end, bool isColored = false) {
        auto const text = render::toText(
            {{.file = file, .start = start, .end = end, .rule = "r", .message = "text"}},
            {.hasSource = true, .isColored = isColored}
        );

        return text.substr(text.find('\n') + 1);
    };

    // The end is after the last byte; a tab stays a tab and a character of two bytes takes one column.
    EXPECT_EQ(
        show({.line = 1, .column = 10}, render::Position{.line = 1, .column = 15}),
        "    1 | \tf(\"\u00e4\", value);\n"
        "      | \t       ^~~~~\n"
    );
    EXPECT_EQ(
        show({.line = 1, .column = 4}, render::Position{.line = 1, .column = 8}),
        "    1 | \tf(\"\u00e4\", value);\n"
        "      | \t  ^~~\n"
    );
    EXPECT_EQ(
        show({.line = 2, .column = 1}, render::Position{.line = 3, .column = 11}),
        "    2 | first(\n"
        "      | ^~~~~~\n"
    );
    EXPECT_EQ(show({.line = 2, .column = 6}, std::nullopt), "    2 | first(\n      |      ^\n");
    EXPECT_EQ(show({.line = 2}, std::nullopt), "    2 | first(\n");
    EXPECT_EQ(show({.line = 2, .column = 90}, std::nullopt), "    2 | first(\n");
    EXPECT_EQ(show({.line = 90}, std::nullopt), "");
    EXPECT_TRUE(show({.line = 2, .column = 6}, std::nullopt, true).contains("\033[1;92m^\033[0m"));

    std::filesystem::remove(file);
    EXPECT_EQ(show({.line = 1}, std::nullopt), "");
}

TEST_F(FindingTest, WritesAReportAsJson)
{
    auto const here = std::filesystem::current_path();
    auto const json = nlohmann::json::parse(
        render::toJson(
            {.hasPassed = true,
             .findings =
                 {{.file = (here / "src/b.cpp").string(),
                   .start = {.line = 2, .column = 3},
                   .end = render::Position{.line = 4, .column = 1},
                   .rule = "rule",
                   .check = "check",
                   .message = "a \"b\" \xff",
                   .severity = render::Severity::Note,
                   .fixit = 1},
                  {.file = "./a.cpp", .start = {.line = 1}, .rule = "r", .message = "m"},
                  {.file = "/elsewhere/c.cpp", .start = {.line = 1}, .rule = "r", .message = "m"}},
             .fixits = {{.title = "fix", .edits = {{.file = here / "src/b.cpp", .start = 5, .end = 7, .text = "x\n"}}}}}
        )
    );

    EXPECT_EQ(
        json,
        nlohmann::json::parse(
            std::format(
                R"JSON({{
        "format": 1, "vibe": "{}", "passed": true,
        "findings": [
            {{"file": "/elsewhere/c.cpp", "line": 1, "rule": "r", "severity": "warning", "message": "m"}},
            {{"file": "a.cpp", "line": 1, "rule": "r", "severity": "warning", "message": "m"}},
            {{"file": "src/b.cpp", "line": 2, "column": 3, "endLine": 4, "endColumn": 1, "rule": "rule",
              "check": "check", "severity": "note", "message": "a \"b\" \ufffd", "fixit": 1}}
        ],
        "fixits": [{{"id": 1, "title": "fix", "edits": [
            {{"file": "src/b.cpp", "startByte": 5, "endByte": 7, "text": "x\n"}}
        ]}}]
    }})JSON",
                VIBE_VERSION
            )
        )
    );
}

}  // namespace
}  // namespace vibe::testing
