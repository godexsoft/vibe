#pragma once

#include <strong_type/type.hpp>

#include <expected>
#include <filesystem>
#include <span>
#include <string>

namespace vibe::util {

/**
 * @brief The whole content of a file to write.
 */
using FileContents = strong::type<std::string, struct file_contents_t>;

/**
 * @brief The path of a file to write.
 */
using OutputFile = strong::type<std::filesystem::path, struct output_file_t>;

/**
 * @brief Reads a whole file.
 *
 * @param filePath The file to read
 * @return The file contents, or why the file could not be read
 * @ingroup vibe_util
 */
std::expected<std::string, std::string>
readFileContents(std::filesystem::path const& filePath);

/**
 * @brief Writes a whole file, creating missing parent directories and replacing existing content.
 *
 * The content goes to a temporary sibling file that is then renamed over @p path, so an
 * existing file is replaced in one step rather than truncated and rewritten. Each call uses its
 * own temporary file, so of several processes that write @p path at once, one wins completely.
 *
 * @param path The file to write
 * @param content The content to write
 * @return Nothing on success, or why the file could not be written
 */
std::expected<void, std::string>
writeFileContents(OutputFile const& path, FileContents const& content);

/**
 * @brief Writes a whole file from consecutive pieces, like the overload for one piece.
 *
 * @param path The file to write
 * @param pieces The content to write, in order
 * @return Nothing on success, or why the file could not be written
 */
std::expected<void, std::string>
writeFileContents(OutputFile const& path, std::span<std::string const> pieces);

/**
 * @brief Whether a file is the temporary one of a `writeFileContents` call that has not finished.
 *
 * @param path The file to check; only its name matters
 * @return Whether the name is one that `writeFileContents` gives
 */
bool
isTemporaryFile(std::filesystem::path const& path);

}  // namespace vibe::util
