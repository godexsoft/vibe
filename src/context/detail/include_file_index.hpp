#pragma once

#include "core/types.hpp"
#include "util/string_hash.hpp"

#include <cstddef>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace vibe::includes::detail {

std::string
normalized(std::filesystem::path const& path);

std::string_view
directoryOf(std::string_view path);

/**
 * @brief Indexes scanned paths for exact and include-suffix lookup.
 */
class FileIndex {
public:
    explicit FileIndex(std::vector<FileInfo> const& files);

    [[nodiscard]] std::optional<std::size_t>
    exact(std::string_view path) const;

    [[nodiscard]] std::optional<std::size_t>
    closest(std::string_view suffix, std::string_view includer) const;

private:
    std::vector<std::string> paths_;
    std::unordered_map<std::string, std::size_t, util::StringHash, std::equal_to<>> byPath_;
    std::unordered_map<std::string, std::vector<std::size_t>, util::StringHash, std::equal_to<>> bySuffix_;
};

}  // namespace vibe::includes::detail
