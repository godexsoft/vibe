#include "app/app_error.hpp"
#include "app/application.hpp"
#include "app/command_line.hpp"
#include "app/spells_command.hpp"
#include "lua/lua_script_runner.hpp"
#include "render/finding_report.hpp"
#include "temp_directory.hpp"

#include <gtest/gtest.h>

#include <expected>
#include <filesystem>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace vibe::testing {
namespace {

TEST(ApplicationTest, DistinguishesSpellFailureFromExecutionError)
{
    EXPECT_EQ(app::exitCode(lua::ScriptOutcome::Passed), 0);
    EXPECT_EQ(app::exitCode(lua::ScriptOutcome::Failed), 1);
    EXPECT_EQ(app::exitCode(std::unexpected(app::AppError{"spell misfired"})), 2);
}

using app::CastCommand;
using app::HelpCommand;
using app::RelicsCommand;
using app::RelicsPurgeCommand;
using app::SpellArguments;
using app::SpellsCommand;
using app::VersionCommand;

/**
 * @brief Parses `vibe` followed by the given words.
 */
std::expected<app::CommandLine, app::AppError>
parse(std::initializer_list<std::string_view> words)
{
    std::vector<std::string> storage{"vibe"};
    storage.insert(storage.end(), words.begin(), words.end());
    std::vector<char*> argv;
    argv.reserve(storage.size());
    for (auto& word : storage)
        argv.push_back(word.data());

    return app::parseCommandLine(std::span(argv));
}

TEST(CommandLineTest, CastsANamedSpellWithItsArguments)
{
    auto const parsed = parse({"cast", "lint-doc", "paths=src", "all=true"});

    ASSERT_TRUE(parsed) << parsed.error();
    auto const& cast = std::get<CastCommand>(parsed->command);
    EXPECT_EQ(cast.root, ".");
    EXPECT_EQ(std::get<std::string>(cast.spell), "lint-doc");
    EXPECT_EQ(cast.arguments, (SpellArguments{{"paths", "src"}, {"all", "true"}}));
    EXPECT_FALSE(parsed->verbose);
    EXPECT_FALSE(parsed->logFile.has_value());
}

TEST(CommandLineTest, CastsASpellFileAndReadsTheSharedOptions)
{
    auto const parsed = parse({"-v", "cast", "--spell", "tools/check.lua", "--log-file", "run.log", "key=value"});

    ASSERT_TRUE(parsed) << parsed.error();
    auto const& cast = std::get<CastCommand>(parsed->command);
    EXPECT_EQ(std::get<std::filesystem::path>(cast.spell), "tools/check.lua");
    EXPECT_EQ(cast.arguments, (SpellArguments{{"key", "value"}}));
    EXPECT_TRUE(parsed->verbose);
    EXPECT_EQ(parsed->logFile, "run.log");
}

TEST(CommandLineTest, ReadsTheFormatOfFindings)
{
    auto const formatOf = [](std::initializer_list<std::string_view> words) {
        auto const parsed = parse(words);
        return parsed.transform([](auto const& line) { return std::get<CastCommand>(line.command).format; });
    };
    EXPECT_EQ(formatOf({"cast", "lint"}), render::ReportFormat::Text);
    EXPECT_EQ(formatOf({"cast", "--format", "text", "lint"}), render::ReportFormat::Text);
    EXPECT_EQ(formatOf({"cast", "--format", "json", "lint", "paths=src"}), render::ReportFormat::Json);
    EXPECT_EQ(formatOf({"cast", "lint", "--format=json"}), render::ReportFormat::Json);

    auto const unknown = parse({"cast", "--format", "xml", "lint"});
    ASSERT_FALSE(unknown);
    EXPECT_TRUE(unknown.error().value_of().contains("'xml'")) << unknown.error();
}

TEST(CommandLineTest, TakesASpellRootBeforeTheCommand)
{
    auto const root = std::filesystem::temp_directory_path().string();
    auto const parsed = parse({root, "spells"});

    ASSERT_TRUE(parsed) << parsed.error();
    EXPECT_EQ(std::get<SpellsCommand>(parsed->command).root, root);
}

TEST(CommandLineTest, ReadsRelicsCommands)
{
    auto const root = std::filesystem::temp_directory_path().string();

    auto const listing = parse({"relics"});
    ASSERT_TRUE(listing) << listing.error();
    EXPECT_TRUE(std::holds_alternative<RelicsCommand>(listing->command));
    auto const rootedListing = parse({root, "relics"});
    ASSERT_TRUE(rootedListing) << rootedListing.error();
    EXPECT_TRUE(std::holds_alternative<RelicsCommand>(rootedListing->command));

    auto const purge = parse({"relics", "purge"});
    ASSERT_TRUE(purge) << purge.error();
    EXPECT_TRUE(std::holds_alternative<RelicsPurgeCommand>(purge->command));
    auto const rootedPurge = parse({root, "relics", "purge"});
    ASSERT_TRUE(rootedPurge) << rootedPurge.error();
    EXPECT_TRUE(std::holds_alternative<RelicsPurgeCommand>(rootedPurge->command));

    auto const rootAlone = parse({root});
    ASSERT_FALSE(rootAlone);
    EXPECT_TRUE(rootAlone.error().value_of().contains("'relics'")) << rootAlone.error();

    EXPECT_FALSE(parse({"relics", "prune"}));
    EXPECT_FALSE(parse({"relics", "purge", "extra"}));
}

TEST(CommandLineTest, ReadsSpellHelpWithAnOptionalRoot)
{
    auto const direct = parse({"help", "lint"});
    ASSERT_TRUE(direct) << direct.error();
    EXPECT_EQ(std::get<HelpCommand>(direct->command).root, ".");
    EXPECT_EQ(std::get<HelpCommand>(direct->command).spell, "lint");

    auto const root = std::filesystem::temp_directory_path().string();
    auto const rooted = parse({root, "help", "lint-doc"});
    ASSERT_TRUE(rooted) << rooted.error();
    EXPECT_EQ(std::get<HelpCommand>(rooted->command).root, root);
    EXPECT_EQ(std::get<HelpCommand>(rooted->command).spell, "lint-doc");
}

TEST(CommandLineTest, SpellHelpReadsTheNearestHeaderWithoutRunningTheSpell)
{
    TempDirectory const tempFs{"vibe_spell_help_test"};
    tempFs.createFile(
        "spells/custom-help-test.lua",
        "-- Test help summary.\n"
        "-- Usage: vibe cast custom-help-test [from=NAME to=NAME]\n"
        "-- More detail.\n"
        "error('must not run')\n"
    );

    ::testing::internal::CaptureStdout();
    auto const result = app::execute(HelpCommand{.root = tempFs.root(), .spell = "custom-help-test"});
    auto const printed = ::testing::internal::GetCapturedStdout();

    ASSERT_TRUE(result) << result.error();
    EXPECT_NE(printed.find("Test help summary."), std::string::npos);
    EXPECT_NE(printed.find("Test help summary.\n\nUsage:\n"), std::string::npos);
    EXPECT_NE(printed.find("vibe cast custom-help-test [from=NAME to=NAME]"), std::string::npos);
    EXPECT_NE(printed.find("to (optional)"), std::string::npos);
    EXPECT_NE(printed.find("\n\nParameters:\n"), std::string::npos);
    EXPECT_NE(printed.find("More detail."), std::string::npos);
    EXPECT_NE(printed.find("\n\nSource: "), std::string::npos);
}

TEST(CommandLineTest, ReadsTheThreadCountInEverySpelling)
{
    for (auto const& words : {
             std::initializer_list<std::string_view>{"-j8", "cast", "lint-doc"},
             std::initializer_list<std::string_view>{"-j", "8", "cast", "lint-doc"},
             std::initializer_list<std::string_view>{"--parallel", "8", "cast", "lint-doc"},
             std::initializer_list<std::string_view>{"cast", "-j8", "lint-doc"},
         }) {
        auto const parsed = parse(words);
        ASSERT_TRUE(parsed) << parsed.error();
        EXPECT_EQ(parsed->threads, 8u);
        EXPECT_EQ(std::get<std::string>(std::get<CastCommand>(parsed->command).spell), "lint-doc");
    }

    auto const parsed = parse({"cast", "lint-doc"});
    ASSERT_TRUE(parsed) << parsed.error();
    EXPECT_FALSE(parsed->threads.has_value());
}

TEST(CommandLineTest, DoesNotMistakeTheThreadCountForASpellRoot)
{
    auto const parsed = parse({"-j", "4", "spells"});

    ASSERT_TRUE(parsed) << parsed.error();
    EXPECT_EQ(std::get<SpellsCommand>(parsed->command).root, ".");
    EXPECT_EQ(parsed->threads, 4u);
}

TEST(CommandLineTest, ReadsTheVersionOption)
{
    auto const parsed = parse({"--version"});

    ASSERT_TRUE(parsed) << parsed.error();
    EXPECT_TRUE(std::holds_alternative<VersionCommand>(parsed->command));
}

TEST(CommandLineTest, RejectsMalformedCommandLines)
{
    auto const expectError = [](std::initializer_list<std::string_view> words, std::string const& expected) {
        auto const parsed = parse(words);
        ASSERT_FALSE(parsed);
        EXPECT_NE(parsed.error().value_of().find(expected), std::string::npos) << parsed.error();
    };

    expectError({}, "Choose a spell");
    expectError({"cast"}, "Choose a spell");
    expectError({"cast", "bad name"}, "Invalid spell name 'bad name'");
    expectError({"help", "bad name"}, "Invalid spell name 'bad name'");
    expectError({"cast", "lint-doc", "paths"}, "Invalid spell argument 'paths'");
    expectError({"cast", "lint-doc", "=value"}, "Invalid spell argument '=value'");
    expectError({"cast", "lint-doc", "bad.key=value"}, "Invalid spell argument 'bad.key=value'");
    expectError({"cast", "lint-doc", "a=1", "a=2"}, "Duplicate spell argument 'a'");
    expectError({".", "cast", "--spell", "x.lua"}, "Pass a spell root or --spell, not both.");
    expectError({"no-such-root", "spells"}, "Spell root 'no-such-root' is not a directory.");
    expectError({"no-such-command"}, "Unknown command 'no-such-command'");
    expectError({"-j0", "cast", "lint-doc"}, "Invalid thread count '0'");
    expectError({"--parallel", "two", "cast", "lint-doc"}, "Invalid thread count 'two'");
}

}  // namespace
}  // namespace vibe::testing
