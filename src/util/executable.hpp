#pragma once

#include <filesystem>
#include <optional>

namespace vibe::util {

/**
 * @brief Finds the running executable.
 *
 * @return Its path, or empty when the system does not tell
 */
std::optional<std::filesystem::path>
executablePath();

}  // namespace vibe::util
