#pragma once

#include "app/app_error.hpp"
#include "render/finding_report.hpp"

#include <cstddef>
#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

/**
 * @file
 * @brief The `vibe` command line and the commands it can run.
 */
namespace vibe::app {

/**
 * @brief The version `vibe --version` prints.
 */
inline constexpr auto kVersion = VIBE_VERSION;

/**
 * @brief `key=value` arguments passed to a spell, in command line order.
 */
using SpellArguments = std::vector<std::pair<std::string, std::string>>;

/**
 * @brief `vibe [root] cast <spell> [key=value...]` or `vibe cast --spell <path> [key=value...]`.
 */
struct CastCommand {
    /**
     * @brief The spell root a spell name is looked up from.
     */
    std::filesystem::path root;

    /**
     * @brief The spell to run: a name looked up from the root, or a Lua file given with `--spell`.
     */
    std::variant<std::string, std::filesystem::path> spell;

    /**
     * @brief The arguments the spell receives as `vibe.args`.
     */
    SpellArguments arguments;

    /**
     * @brief How the findings of the spell are shown.
     */
    render::ReportFormat format = render::ReportFormat::Text;
};

/**
 * @brief `vibe [root] spells`: lists the spells a cast can name.
 */
struct SpellsCommand {
    /**
     * @brief The spell root whose spells are listed, before the user and bundled spells.
     */
    std::filesystem::path root;
};

/**
 * @brief `vibe relics`: lists the relics, which are saved scans, of the project in the current directory.
 */
struct RelicsCommand {};

/**
 * @brief `vibe relics purge`: removes the relics of the project in the current directory.
 */
struct RelicsPurgeCommand {};

/**
 * @brief `vibe [root] help <spell>`: prints a spell's header documentation.
 */
struct HelpCommand {
    /**
     * @brief The spell root searched before user and bundled spells.
     */
    std::filesystem::path root;

    /**
     * @brief The name of the spell whose header is shown.
     */
    std::string spell;
};

/**
 * @brief `vibe --version`.
 */
struct VersionCommand {};

/**
 * @brief One of the commands `vibe` runs.
 */
using Command =
    std::variant<CastCommand, SpellsCommand, RelicsCommand, RelicsPurgeCommand, HelpCommand, VersionCommand>;

/**
 * @brief A parsed command line: the command and the options shared by every command.
 */
struct CommandLine {
    /**
     * @brief The command to run.
     */
    Command command;

    /**
     * @brief Whether debug messages are shown.
     */
    bool verbose = false;

    /**
     * @brief A file that receives status and messages instead of stderr.
     */
    std::optional<std::string> logFile;

    /**
     * @brief The number of worker threads from `-j` or `--parallel`, if given.
     */
    std::optional<std::size_t> threads;
};

/**
 * @brief Parses the `vibe` command line.
 *
 * Only the words are interpreted here: a spell name is checked for valid characters but not looked up.
 * `--help` prints the usage and exits.
 *
 * @param argv The program arguments, starting with the program name
 * @return The command line, or a message describing the mistake
 */
std::expected<CommandLine, AppError>
parseCommandLine(std::span<char* const> argv);

}  // namespace vibe::app
