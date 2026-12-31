#pragma once

#include <filesystem>
#include <set>
#include <vector>

namespace vibe::analysis::detail {

/**
 * @brief The files of a project after some were edited, added, or removed.
 */
struct InputUpdate {
    /**
     * @brief All files the project has now.
     */
    std::vector<std::filesystem::path> inputs;

    /**
     * @brief The named files, spelled as in the project.
     */
    std::set<std::filesystem::path> touched;

    /**
     * @brief The files of the project that no longer exist.
     */
    std::vector<std::filesystem::path> removed;
};

/**
 * @brief Finds out which files a project has after some files changed.
 *
 * @param inputs The files of the project until now
 * @param files The files that were edited, added, or removed, in any spelling
 * @return The files; new ones keep a sorted list sorted, and are added at the end otherwise
 */
InputUpdate
updateInputs(std::vector<std::filesystem::path> const& inputs, std::vector<std::filesystem::path> const& files);

}  // namespace vibe::analysis::detail
