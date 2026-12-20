#pragma once

#include "core/types.hpp"
#include "util/pattern_string.hpp"

#include <expected>
#include <string>
#include <vector>

/**
 * @brief Shared filesystem, file discovery, and text utilities.
 *
 * Provides helpers for reading and writing files, matching source paths, and normalizing text.
 */
namespace vibe::util {

/**
 * @brief Recursively finds files whose paths match any of the patterns.
 *
 * @param dirs The directories to search
 * @param patterns Regular expressions matched against file paths
 * @return The absolute paths of the matching files, sorted and without duplicates, or why the search could not run,
 * such as an invalid pattern
 *
 * @code{.cpp}
 * // vibe: compile
 * std::vector<vibe::DirectoryPath> dirs{
 *     vibe::DirectoryPath{std::filesystem::path{"src"}}
 * };
 * std::vector<vibe::util::PatternString> patterns{
 *     vibe::util::PatternString{R"(.*\.cpp$)"}
 * };
 * [[maybe_unused]] auto files = vibe::util::findAbsoluteSourceFiles(dirs, patterns).value();
 * @endcode
 */
std::expected<std::vector<SourceFile>, std::string>
findAbsoluteSourceFiles(std::vector<DirectoryPath> const& dirs, std::vector<PatternString> const& patterns);

}  // namespace vibe::util
