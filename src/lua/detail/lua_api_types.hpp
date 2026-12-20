#pragma once

#include "util/file_io.hpp"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <string>
#include <unordered_map>

namespace vibe::lua::detail {

/**
 * @brief One file for `vibe.writeFilesParallel` to write.
 */
struct FileWrite {
    util::OutputFile path;
    util::FileContents content;
};

/**
 * @brief Render data kept per template between cached renders, with the ids already frozen into it.
 */
struct CachedTemplateData {
    nlohmann::json data = nlohmann::json::object();
    std::unordered_map<std::string, std::uint64_t> frozenIds;
};

}  // namespace vibe::lua::detail
