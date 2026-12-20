#pragma once

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

/**
 * @brief Discovers and lists named spells in project and user directories.
 */
namespace vibe::spells {

/**
 * @brief The user's directories that hold spells outside any project.
 */
struct UserDirectories {
    /**
     * @brief The home directory, from `HOME`, if known.
     */
    std::optional<std::filesystem::path> home;

    /**
     * @brief The configuration directory, from `XDG_CONFIG_HOME`, if set.
     */
    std::optional<std::filesystem::path> configHome;

    /**
     * @brief Reads the directories from the environment.
     *
     * @return The user directories found in environment variables
     */
    static UserDirectories
    fromEnvironment();
};

/**
 * @brief A spell found by name, with the spells of the same name it hides.
 */
struct SpellEntry {
    /**
     * @brief The spell name: the file name without `.lua`.
     */
    std::string name;

    /**
     * @brief The spell file that a cast by this name runs.
     */
    std::filesystem::path path;

    /**
     * @brief The spell files of the same name in farther directories.
     */
    std::vector<std::filesystem::path> shadowed;
};

/**
 * @brief The directories searched for a named spell, nearest first.
 *
 * The root's `spells/` and `.spells/` come first, then the user's
 * `$XDG_CONFIG_HOME/vibe/spells/` (by default `~/.config/vibe/spells/`) and
 * `~/.vibe/spells/`, then `$VIBE_BUNDLED_SPELLS` when set, and finally the
 * installed `share/vibe/spells` beside the executable. A directory
 * reached twice is searched once.
 *
 * @param root The spell root; relative paths stay relative to the current directory
 * @param user The user's home and configuration directories
 * @return The directories, nearest first, whether or not they exist
 */
std::vector<std::filesystem::path>
searchDirectories(std::filesystem::path const& root, UserDirectories const& user);

/**
 * @brief Finds the spell a cast by name runs: the nearest `<name>.lua`.
 *
 * @param name The spell name, without `.lua`
 * @param directories The directories to search, nearest first
 * @return The spell file, or empty if no directory holds one
 */
std::optional<std::filesystem::path>
find(std::string_view name, std::span<std::filesystem::path const> directories);

/**
 * @brief Lists every spell a cast by name can run, sorted by name.
 *
 * A spell is a `.lua` file directly in a search directory; subdirectories such as `lib/`
 * and `templates/` hold what spells load, not spells.
 *
 * @param directories The directories to search, nearest first
 * @return One entry per name, for its nearest file
 */
std::vector<SpellEntry>
list(std::span<std::filesystem::path const> directories);

/**
 * @brief The one-line summary of a spell: the text of its first `--` comment line.
 *
 * @param spell The spell file
 * @return The summary, or empty if the file does not start with a comment
 */
std::string
summary(std::filesystem::path const& spell);

/**
 * @brief Checks whether a name can name a spell.
 *
 * @param name The candidate spell name
 * @return Whether it contains only letters, digits, `-`, and `_`
 */
bool
isValidName(std::string_view name);

/**
 * @brief Spells a path as the user knows it: from `~` when it is under the home directory.
 *
 * @param path The path to show
 * @param user The user's home and configuration directories
 * @return The path to show in messages
 */
std::string
displayPath(std::filesystem::path const& path, UserDirectories const& user);

/**
 * @brief Lists directories for a message, as in `spells/, .spells/, ~/.vibe/spells/`.
 *
 * @param directories The directories to show
 * @param user The user's home and configuration directories
 * @return The comma-separated directories, each with a trailing `/`
 */
std::string
displayDirectories(std::span<std::filesystem::path const> directories, UserDirectories const& user);

}  // namespace vibe::spells
