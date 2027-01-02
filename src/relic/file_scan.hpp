#pragma once

#include "core/types.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace vibe::relic {

/**
 * @brief The result of scanning one file, before it was merged with others.
 */
struct FileScan {
    /**
     * @brief The declarations of this file alone; nothing for an empty file.
     */
    std::optional<Context> context;

    /**
     * @brief The warnings the scan gave.
     */
    std::vector<std::string> warnings;
};

/**
 * @brief Results of single files by path, as spelled for the scan.
 */
using FileScans = std::unordered_map<std::string, FileScan>;

/**
 * @brief Encodes the result of one file, for a relic to keep.
 *
 * @param context The declarations of this file alone; nothing for an empty file
 * @param warnings The warnings the scan gave
 * @return The bytes
 */
std::string
encodeFileScan(std::optional<Context> const& context, std::vector<std::string> const& warnings);

/**
 * @brief Restores the result of one file.
 *
 * @param bytes What `encodeFileScan` returned
 * @return The result, or nothing when the bytes are damaged
 */
std::optional<FileScan>
decodeFileScan(std::string_view bytes);

}  // namespace vibe::relic
