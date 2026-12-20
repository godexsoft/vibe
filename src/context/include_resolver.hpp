#pragma once

#include "core/types.hpp"

#include <vector>

/**
 * @brief Resolves `#include` directives to scanned files.
 */
namespace vibe::includes {

/**
 * @brief Sets `resolved` on each include that refers to one of @p files.
 *
 * A quoted path is first tried relative to the including file. Otherwise, a file matches when its path
 * ends with the written path at a directory boundary, as it would under some include directory. When
 * several files match, the one sharing the most leading directories with the including file wins; a tie
 * leaves the include unresolved. Files that were not scanned, such as system headers, never resolve.
 *
 * @param files The scanned files to update
 */
void
resolve(std::vector<FileInfo>& files);

}  // namespace vibe::includes
