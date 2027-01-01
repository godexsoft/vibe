#include "app/command_line.hpp"

#include "app/app_error.hpp"
#include "app/spell_catalog.hpp"
#include "render/finding_report.hpp"
#include "util/monadic_pipe.hpp"  // IWYU pragma: keep

#include <argparse/argparse.hpp>
#include <fn/transform.hpp>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstddef>
#include <exception>
#include <expected>
#include <filesystem>
#include <format>
#include <iterator>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

namespace vibe::app {

constexpr auto kCurrentDirectory = ".";

namespace {

constexpr auto kProgramName = "vibe";
constexpr auto kCastCommand = "cast";
constexpr auto kSpellsCommand = "spells";
constexpr auto kRelicsCommand = "relics";
constexpr auto kPurgeCommand = "purge";
constexpr auto kHelpCommand = "help";
constexpr auto kSpellArguments = "spell";
constexpr auto kSpellOption = "--spell";
constexpr auto kVerboseOption = "--verbose";
constexpr auto kVersionOption = "--version";
constexpr auto kLogFileOption = "--log-file";
constexpr auto kFormatOption = "--format";
constexpr auto kParallelShortOption = "-j";
constexpr auto kParallelOption = "--parallel";

/**
 * @brief Whether an option takes the next word as its value.
 */
bool
isOptionWithValue(std::string_view word)
{
    return word == kLogFileOption || word == kFormatOption || word == kParallelShortOption || word == kParallelOption;
}

/**
 * @brief Splits `-j8` into `-j 8`, so both spellings reach the parser the same way.
 */
void
splitAttachedThreadCounts(std::vector<std::string>& arguments)
{
    for (auto word = arguments.begin(); word != arguments.end(); ++word) {
        if (word->size() > 2 && word->starts_with(kParallelShortOption)) {
            auto count = word->substr(2);
            *word = kParallelShortOption;
            word = arguments.insert(std::next(word), std::move(count));
        }
    }
}

/**
 * @brief Reads the worker thread count given with `-j` or `--parallel`: a whole number of at least 1.
 */
std::expected<std::optional<std::size_t>, AppError>
readThreadCount(std::optional<std::string> const& value)
{
    if (!value.has_value())
        return std::nullopt;

    std::size_t threads = 0;
    auto const* const end = value->data() + value->size();
    auto const [stop, error] = std::from_chars(value->data(), end, threads);
    if (error != std::errc{} || stop != end || threads == 0) {
        return std::unexpected(
            AppError{
                std::format("Invalid thread count '{}' for -j or --parallel; use a whole number of at least 1.", *value)
            }
        );
    }

    return threads;
}

/**
 * @brief Reads the format of findings given with `--format`.
 */
std::expected<render::ReportFormat, AppError>
readFormat(std::optional<std::string> const& value)
{
    static constexpr auto kText = "text";
    static constexpr auto kJson = "json";

    if (not value.has_value() || *value == kText)
        return render::ReportFormat::Text;

    if (*value == kJson)
        return render::ReportFormat::Json;

    return std::unexpected(AppError{std::format("Invalid format '{}' for --format; use 'text' or 'json'.", *value)});
}

/**
 * @brief Adds `-j N` and `--parallel N` to a parser.
 */
void
addParallelOption(argparse::ArgumentParser& parser)
{
    static constexpr auto kN = "N";
    static constexpr auto kParallelHelp = "Run with N worker threads (default: 80% of the hardware threads)";

    parser.add_argument(kParallelShortOption, kParallelOption).metavar(kN).help(kParallelHelp);
}

/**
 * @brief Removes the spell root from `vibe [root] cast ...` or `vibe [root] spells`, if one is given.
 *
 * The root is the first word that is neither an option, an option's value, nor a command.
 */
std::optional<std::string>
takeSpellRoot(std::vector<std::string>& arguments)
{
    for (auto word = std::next(arguments.begin()); word != arguments.end(); ++word) {
        if (isOptionWithValue(*word)) {
            if (std::next(word) == arguments.end())
                break;

            ++word;
            continue;
        }

        if (word->starts_with('-'))
            continue;

        if (*word == kCastCommand || *word == kSpellsCommand || *word == kRelicsCommand || *word == kHelpCommand)
            return std::nullopt;

        auto root = std::move(*word);
        arguments.erase(word);
        return root;
    }

    return std::nullopt;
}

/**
 * @brief Reads `key=value` words; keys use letters, digits, `-`, and `_`, and may appear once.
 */
std::expected<SpellArguments, AppError>
readSpellArguments(std::span<std::string const> values)
{
    SpellArguments spellArguments;
    for (auto const& value : values) {
        auto const equal = value.find('=');
        auto const key = value.substr(0, equal);
        auto const isAllowed = [](auto ch) { return std::isalnum(ch) || ch == '-' || ch == '_'; };

        if (equal == std::string::npos || key.empty() || !std::ranges::all_of(key, isAllowed))
            return std::unexpected(AppError{std::format("Invalid spell argument '{}'; expected key=value.", value)});

        if (std::ranges::any_of(spellArguments, [&](auto const& argument) { return argument.first == key; }))
            return std::unexpected(AppError{std::format("Duplicate spell argument '{}'.", key)});

        spellArguments.emplace_back(key, value.substr(equal + 1));
    }

    return spellArguments;
}

/**
 * @brief Reads the words after `cast`: a spell name or `--spell <path>`, then the spell's arguments.
 */
std::expected<CastCommand, AppError>
readCast(argparse::ArgumentParser const& cast, std::optional<std::string> const& root)
{
    static constexpr auto kPassASpellRootOrSpellNot = "Pass a spell root or --spell, not both.";
    static constexpr auto kChooseASpellWithCastNameOr = "Choose a spell with 'cast <name>' or 'cast --spell <path>'.";

    auto const format = readFormat(cast.present<std::string>(kFormatOption));
    if (not format.has_value())
        return std::unexpected(format.error());

    auto const words = cast.present<std::vector<std::string>>(kSpellArguments).value_or(std::vector<std::string>{});
    auto const withArguments =
        [&](std::variant<std::string, std::filesystem::path> spell, std::span<std::string const> values) {
            return readSpellArguments(values)  //
                | fn::transform([&](SpellArguments arguments) {
                       return CastCommand{
                           .root = root.value_or(kCurrentDirectory),
                           .spell = std::move(spell),
                           .arguments = std::move(arguments),
                           .format = *format,
                       };
                   });
        };

    if (auto const path = cast.present<std::string>(kSpellOption)) {
        if (root.has_value())
            return std::unexpected(AppError{kPassASpellRootOrSpellNot});

        return withArguments(std::filesystem::path(*path), words);
    }

    if (words.empty())
        return std::unexpected(AppError{kChooseASpellWithCastNameOr});

    auto const& name = words.front();
    if (!spells::isValidName(name))
        return std::unexpected(AppError{std::format("Invalid spell name '{}'.", name)});

    return withArguments(name, std::span(words).subspan(1));
}

}  // namespace

std::expected<CommandLine, AppError>
parseCommandLine(std::span<char* const> argv)
{
    static constexpr auto kProgramDescription =
        "Cast a spell:\n"
        "  vibe [root] cast <spell> [key=value...]   runs the nearest <spell>.lua; root defaults "
        "to .\n"
        "  vibe cast --spell <path> [key=value...]   runs the Lua file at <path>\n"
        "  vibe [root] spells                        lists the spells a cast can name\n"
        "  vibe relics                               lists the saved scans of the project\n"
        "  vibe relics purge                         removes the saved scans of the project\n"
        "  vibe [root] help <spell>                  shows a spell's usage and parameters\n"
        "The root only selects where spells are searched for; the project is the current directory.\n"
        "A named spell is searched for in <root>/spells/, <root>/.spells/, "
        "~/.config/vibe/spells/\n"
        "~/.vibe/spells/, $VIBE_BUNDLED_SPELLS, and installed share/vibe/spells, in that order.";
    static constexpr auto kRunALuaSpellWithOptionalKey = "Run a Lua spell with optional key=value arguments";
    static constexpr auto kPathMetavar = "PATH";
    static constexpr auto kPathToALuaSpellToRun = "Path to a Lua spell to run instead of a named one";
    static constexpr auto kSpellKeyValue = "spell key=value";
    static constexpr auto kSpellNameWithoutLuaThenItsArguments = "Spell name, without .lua, then its arguments";
    static constexpr auto kFormatMetavar = "text|json";
    static constexpr auto kFormatHelp = "Show findings as text (default), or as JSON on stdout";
    static constexpr auto kAppendStatusAndMessagesToALog = "Append status and messages to a log file";
    static constexpr auto kListTheSpellsACastCanName =
        "List the spells a cast can name, nearest first where names repeat";
    static constexpr auto kListRelics = "List the saved scans of the project in the current directory";
    static constexpr auto kPurgeRelics = "Remove the saved scans of the project in the current directory";
    static constexpr auto kShowSpellHelp = "Show the usage and parameters from a spell's header comments";
    static constexpr auto kSpellMetavar = "spell";
    static constexpr auto kVerboseShortOption = "-v";
    static constexpr auto kEnableVerboseOutputLogging = "Enable verbose output logging";
    static constexpr auto kPrintTheVersionAndExit = "Print the version and exit";
    static constexpr auto kMissingSpellMessage =
        "Choose a spell with 'cast <name>' or 'cast --spell <path>'; 'spells' lists them.";

    std::vector<std::string> arguments(argv.begin(), argv.end());
    splitAttachedThreadCounts(arguments);
    auto const root = takeSpellRoot(arguments);

    // The default arguments would claim -v for --version; -v is short for --verbose instead.
    argparse::ArgumentParser program(kProgramName, kVersion, argparse::default_arguments::help);
    program.add_description(kProgramDescription);
    argparse::ArgumentParser cast(kCastCommand);
    cast.add_description(kRunALuaSpellWithOptionalKey);
    cast.add_argument(kSpellOption).metavar(kPathMetavar).help(kPathToALuaSpellToRun);
    cast.add_argument(kSpellArguments)
        .nargs(argparse::nargs_pattern::any)
        .metavar(kSpellKeyValue)
        .help(kSpellNameWithoutLuaThenItsArguments);
    cast.add_argument(kFormatOption).metavar(kFormatMetavar).help(kFormatHelp);
    cast.add_argument(kLogFileOption).help(kAppendStatusAndMessagesToALog);
    addParallelOption(cast);
    program.add_subparser(cast);
    argparse::ArgumentParser catalog(kSpellsCommand);
    catalog.add_description(kListTheSpellsACastCanName);
    program.add_subparser(catalog);
    argparse::ArgumentParser relics(kRelicsCommand);
    relics.add_description(kListRelics);
    argparse::ArgumentParser purge(kPurgeCommand);
    purge.add_description(kPurgeRelics);
    relics.add_subparser(purge);
    program.add_subparser(relics);

    argparse::ArgumentParser help(kHelpCommand);
    help.add_description(kShowSpellHelp);
    help.add_argument(kSpellArguments).nargs(1).metavar(kSpellMetavar);

    program.add_subparser(help);

    program.add_argument(kVerboseShortOption, kVerboseOption)
        .default_value(false)
        .implicit_value(true)
        .help(kEnableVerboseOutputLogging);
    program.add_argument(kVersionOption).default_value(false).implicit_value(true).help(kPrintTheVersionAndExit);
    program.add_argument(kLogFileOption).help(kAppendStatusAndMessagesToALog);
    addParallelOption(program);

    try {
        program.parse_args(arguments);
    } catch (std::exception const& err) {
        return std::unexpected(AppError{std::format("{}\n{}", err.what(), program.help().str())});
    }

    auto commandLine = CommandLine{
        .command = VersionCommand{},
        .verbose = program.get<bool>(kVerboseOption),
        .logFile = cast.present<std::string>(kLogFileOption).or_else([&] {
            return program.present<std::string>(kLogFileOption);
        }),
    };

    auto threads = readThreadCount(cast.present<std::string>(kParallelOption).or_else([&] {
        return program.present<std::string>(kParallelOption);
    }));

    if (not threads.has_value())
        return std::unexpected(std::move(threads.error()));

    commandLine.threads = *threads;

    if (program.get<bool>(kVersionOption))
        return commandLine;

    auto const commandUsed = program.is_subcommand_used(cast)
        || program.is_subcommand_used(catalog)
        || program.is_subcommand_used(relics)
        || program.is_subcommand_used(help);
    if (root.has_value() && !std::filesystem::is_directory(*root)) {
        if (!commandUsed) {
            return std::unexpected(
                AppError{std::format("Unknown command '{}'; use 'cast', 'spells', 'relics', or 'help'.", *root)}
            );
        }

        return std::unexpected(AppError{std::format("Spell root '{}' is not a directory.", *root)});
    }

    if (program.is_subcommand_used(catalog)) {
        commandLine.command = SpellsCommand{.root = root.value_or(kCurrentDirectory)};
        return commandLine;
    }

    if (program.is_subcommand_used(relics)) {
        if (relics.is_subcommand_used(purge)) {
            commandLine.command = RelicsPurgeCommand{};
            return commandLine;
        }

        commandLine.command = RelicsCommand{};
        return commandLine;
    }

    if (program.is_subcommand_used(help)) {
        auto const name = help.get<std::string>(kSpellArguments);
        if (!spells::isValidName(name))
            return std::unexpected(AppError{std::format("Invalid spell name '{}'.", name)});

        commandLine.command = HelpCommand{.root = root.value_or(kCurrentDirectory), .spell = name};
        return commandLine;
    }

    if (!program.is_subcommand_used(cast)) {
        if (root.has_value()) {
            return std::unexpected(
                AppError{
                    std::format("Expected 'cast', 'spells', 'relics', or 'help' after the spell root '{}'.", *root)
                }
            );
        }

        return std::unexpected(AppError{kMissingSpellMessage});
    }

    return readCast(cast, root) | fn::transform([&](CastCommand command) {
               commandLine.command = std::move(command);
               return std::move(commandLine);
           });
}

}  // namespace vibe::app
