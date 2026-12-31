#pragma once

#include "core/types.hpp"
#include "relic/store.hpp"

#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace vibe::testing {

inline std::string
readFile(std::filesystem::path const& path)
{
    std::ifstream stream(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(stream), {}};
}

inline void
writeFile(std::filesystem::path const& path, std::string_view content)
{
    std::ofstream(path, std::ios::binary | std::ios::trunc) << content;
}

inline std::vector<std::filesystem::path>
relicFiles(std::filesystem::path const& directory)
{
    std::error_code error;
    std::vector<std::filesystem::path> found;
    for (auto const& entry : std::filesystem::directory_iterator(directory, error)) {
        if (entry.path().extension() == ".relic")
            found.push_back(entry.path());
    }

    return found;
}

inline Context
contextNamed(std::string const& name)
{
    Context context;
    context.functions.push_back({.name = name});

    return context;
}

/**
 * @brief The store of a project whose relics are in a directory, wherever its files are.
 */
inline relic::Store
storeIn(std::filesystem::path const& directory)
{
    return {std::filesystem::path("/"), directory};
}

}  // namespace vibe::testing
