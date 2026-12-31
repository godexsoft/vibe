#pragma once

#include <expected>
#include <filesystem>
#include <string>

namespace vibe::relic::detail {

/**
 * @brief Chooses the directory for the relics of a project, without creating it.
 *
 * `VIBE_RELIC_DIR` replaces the user's cache directory; setting it to nothing turns relics off.
 *
 * @param root The canonical root of the project
 * @return The directory, or why there is none
 */
std::expected<std::filesystem::path, std::string>
cacheDirectory(std::filesystem::path const& root);

}  // namespace vibe::relic::detail
