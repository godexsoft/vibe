#pragma once

#include "core/types.hpp"

#include <filesystem>
#include <vector>

namespace vibe::analysis {

/**
 * @brief Follows project includes from target files, scanning the whole project if a quoted include cannot be resolved.
 *
 * @param targets The files whose include graphs should be followed
 * @param rootPath The root used to resolve project paths and include directories
 * @return The discovered source files
 */
std::vector<SourceFile>
discoverIncludes(std::vector<SourceFile> const& targets, std::filesystem::path const& rootPath);

}  // namespace vibe::analysis
