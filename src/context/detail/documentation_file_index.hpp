#pragma once

#include "context/symbol_resolver.hpp"
#include "core/types.hpp"

#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vibe::detail {

/**
 * @brief Finds the scanned files that documentation names.
 */
class DocumentationFileIndex {
public:
    /**
     * @brief Indexes the scanned files.
     *
     * @param files The files; they must outlive the index and keep their addresses
     */
    explicit DocumentationFileIndex(std::vector<FileInfo>& files);

    /**
     * @brief Finds the file that documentation names.
     *
     * @param target The path as written; empty for the file that contains the documentation
     * @param origin The file that contains the documentation
     * @param allowRelativeSuffix Whether a path with directories can match the end of a longer path
     * @return The file, or null and why there is not exactly one
     */
    [[nodiscard]] std::pair<symbol_resolution::Resolution, FileInfo*>
    find(std::filesystem::path const& target, std::filesystem::path const& origin, bool allowRelativeSuffix) const;

private:
    std::unordered_map<std::string, FileInfo*> byName_;
    // Names are views of the keys of `byName_`.
    std::unordered_map<std::string_view, std::vector<std::pair<std::string_view, FileInfo*>>> byLastComponent_;
};

}  // namespace vibe::detail
