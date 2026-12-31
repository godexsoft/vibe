#pragma once

#include "util/executable.hpp"

#include <filesystem>
#include <optional>
#include <system_error>

namespace vibe::util {

/**
 * @brief Finds the spell directory installed beside the running executable.
 *
 * @return The directory, or empty for a development build
 */
inline std::optional<std::filesystem::path>
installedSpellDirectory()
{
    namespace fs = std::filesystem;
    auto const executable = executablePath();
    if (!executable.has_value())
        return std::nullopt;

    constexpr auto kInstalledSpells = "share/vibe/spells";
    std::error_code error;
    auto spells = executable->parent_path().parent_path() / kInstalledSpells;
    if (fs::is_directory(spells, error))
        return spells;

    return std::nullopt;
}

}  // namespace vibe::util
