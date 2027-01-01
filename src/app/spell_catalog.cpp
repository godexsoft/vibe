#include "app/spell_catalog.hpp"

#include "util/installed_spells.hpp"
#include "util/ranges.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace vibe::spells {

namespace ranges = vibe::util::ranges;
namespace {

namespace fs = std::filesystem;

constexpr auto kSpellExtension = ".lua";

std::optional<fs::path>
environmentPath(char const* name)  // NOLINT(prefer-string-view) getenv needs the terminating null
{
    if (auto const* value = std::getenv(name); value != nullptr && *value != '\0')
        return fs::path(value);

    return std::nullopt;
}

/**
 * The same directory reached two ways compares equal once both exist.
 */
bool
isSameDirectory(fs::path const& a, fs::path const& b)
{
    std::error_code error;
    if (fs::equivalent(a, b, error))
        return true;

    return a.lexically_normal() == b.lexically_normal();
}

}  // namespace

UserDirectories
UserDirectories::fromEnvironment()
{
    static constexpr auto kHomeEnvironmentVariable = "HOME";
    static constexpr auto kXdgConfigHomeEnvironmentVariable = "XDG_CONFIG_HOME";

    return {
        .home = environmentPath(kHomeEnvironmentVariable),
        .configHome = environmentPath(kXdgConfigHomeEnvironmentVariable),
    };
}

std::vector<fs::path>
searchDirectories(fs::path const& root, UserDirectories const& user)
{
    static constexpr auto kSpells = "spells";
    static constexpr auto kDotSpellsDirectory = ".spells";
    static constexpr auto kVibe = "vibe";
    static constexpr auto kConfig = ".config";
    static constexpr auto kDotVibeDirectory = ".vibe";
    static constexpr auto kBundledSpellsEnvironmentVariable = "VIBE_BUNDLED_SPELLS";

    std::vector<fs::path> candidates{root / kSpells, root / kDotSpellsDirectory};
    if (user.configHome.has_value()) {
        candidates.push_back(*user.configHome / kVibe / kSpells);
    } else if (user.home.has_value()) {
        candidates.push_back(*user.home / kConfig / kVibe / kSpells);
    }

    if (user.home.has_value())
        candidates.push_back(*user.home / kDotVibeDirectory / kSpells);

    if (auto bundled = environmentPath(kBundledSpellsEnvironmentVariable))
        candidates.push_back(*bundled);

    if (auto installed = util::installedSpellDirectory())
        candidates.push_back(*installed);

    std::vector<fs::path> directories;
    for (auto& candidate : candidates) {
        candidate = candidate.lexically_normal();
        if (std::ranges::none_of(directories, [&](fs::path const& seen) { return isSameDirectory(seen, candidate); }))
            directories.push_back(std::move(candidate));
    }

    return directories;
}

std::optional<fs::path>
find(std::string_view name, std::span<fs::path const> directories)
{
    auto const spellIn = [&](fs::path const& directory) {
        return directory / std::format("{}{}", name, kSpellExtension);
    };
    auto const isSpell = [](fs::path const& spell) {
        std::error_code error;
        return fs::is_regular_file(spell, error);
    };

    return directories | std::views::transform(spellIn) | std::views::filter(isSpell) | ranges::first;
}

std::vector<SpellEntry>
list(std::span<fs::path const> directories)
{
    std::map<std::string, SpellEntry> entries;
    for (auto const& directory : directories) {
        std::error_code error;
        if (!fs::is_directory(directory, error))
            continue;

        std::vector<fs::path> files;
        for (auto const& entry : fs::directory_iterator(directory, error)) {
            auto const& path = entry.path();
            std::error_code fileError;
            if (path.extension() == kSpellExtension
                && entry.is_regular_file(fileError)
                && isValidName(path.stem().string()))
                files.push_back(path);
        }

        std::ranges::sort(files);
        for (auto& file : files) {
            auto const name = file.stem().string();
            if (auto const found = entries.find(name); found != entries.end()) {
                found->second.shadowed.push_back(std::move(file));
            } else {
                entries.emplace(name, SpellEntry{.name = name, .path = std::move(file), .shadowed = {}});
            }
        }
    }

    return entries | std::views::values | std::views::as_rvalue | std::ranges::to<std::vector>();
}

std::string
summary(fs::path const& spell)
{
    static constexpr auto kLongOptionPrefix = "--";
    static constexpr auto kListIndentCharacters = "- \t";
    static constexpr auto kWhitespace = " \t\r";

    std::ifstream file(spell);
    std::string line;
    if (!std::getline(file, line) || !line.starts_with(kLongOptionPrefix))
        return {};

    auto const start = line.find_first_not_of(kListIndentCharacters);
    if (start == std::string::npos)
        return {};

    auto const end = line.find_last_not_of(kWhitespace);

    return line.substr(start, end - start + 1);
}

bool
isValidName(std::string_view name)
{
    return !name.empty()
        && std::ranges::all_of(name, [](unsigned char ch) { return std::isalnum(ch) || ch == '-' || ch == '_'; });
}

std::string
displayPath(fs::path const& path, UserDirectories const& user)
{
    static constexpr auto kParentDirectory = "..";
    static constexpr auto kHomeDirectoryMarker = "~";

    if (user.home.has_value()) {
        auto const relative = path.lexically_relative(*user.home);
        if (!relative.empty() && *relative.begin() != kParentDirectory)
            return (fs::path(kHomeDirectoryMarker) / relative).string();
    }

    return path.string();
}

std::string
displayDirectories(std::span<fs::path const> directories, UserDirectories const& user)
{
    static constexpr std::string_view kCommaSpace = ", ";

    return directories
        | std::views::transform([&](fs::path const& directory) {
               return std::format("{}/", displayPath(directory, user));
           })
        | std::views::join_with(kCommaSpace)
        | std::ranges::to<std::string>();
}

}  // namespace vibe::spells
