#pragma once

#include "core/types.hpp"
#include "parse/source_processing.hpp"
#include "relic/file_scan.hpp"

#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace vibe::parse::detail {

/**
 * @brief The result of scanning one file.
 */
struct ScannedFile {
    /**
     * @brief The `util::checksum` of the text, which tells whether the file changed.
     */
    std::uint64_t textHash{};

    /**
     * @brief The declarations of this file alone; nothing for an empty file.
     */
    std::optional<Context> context;

    /**
     * @brief The text and tree, when the options keep them.
     */
    ProcessedFile kept;

    /**
     * @brief The warnings the scan gave.
     */
    std::vector<std::string> warnings;
};

/**
 * @brief Whether a scan keeps the source text and syntax tree of a file.
 *
 * @param options The scan options
 * @param path The file
 * @return Whether the options choose the file and it can have a tree
 */
bool
isTreeKept(SourceProcessingOptions const& options, std::filesystem::path const& path);

/**
 * @brief Reads a file, without scanning it.
 *
 * @param path The file
 * @return The text, or a failure that names the file
 */
std::expected<std::string, std::string>
readSource(std::filesystem::path const& path);

/**
 * @brief Extracts the declarations of one file.
 *
 * @param path The file
 * @param source Its text
 * @param options The scan options
 * @return The result, or a failure that names the file
 */
std::expected<ScannedFile, std::string>
scanFile(std::filesystem::path const& path, std::string source, SourceProcessingOptions const& options);

/**
 * @brief Does the same as `scanFile` with a result that is known, and repeats its warnings.
 *
 * @param path The file
 * @param source Its text
 * @param known The result of an earlier scan of the same text
 * @param options The scan options
 * @return The result, or a failure that names the file
 */
std::expected<ScannedFile, std::string>
restoreFile(
    std::filesystem::path const& path,
    std::string source,
    relic::FileScan known,
    SourceProcessingOptions const& options
);

}  // namespace vibe::parse::detail
