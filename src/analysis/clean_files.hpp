#pragma once

#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace vibe::analysis {

class Project;

/**
 * @brief A check and files of a project that it is responsible for.
 */
struct CheckedFiles {
    /**
     * @brief Identifies the check with everything that decides its answer besides the files, such as its code and
     * settings.
     */
    std::string check;

    /**
     * @brief The files.
     */
    std::vector<std::filesystem::path> files;

    /**
     * @brief Whether the answer about a file also depends on the declarations its text refers to. Otherwise, it depends
     * on the path and text of the file alone.
     */
    bool usesDeclarations{};
};

/**
 * @brief Selects the files that have to be checked, because `rememberClean` was not told that they are clean.
 *
 * A file also has to be checked again after its text changed and, when the check uses declarations, after one changed
 * that the text can refer to.
 *
 * @param project The project that holds the files
 * @param checks The checks with all files they are responsible for
 * @return For each check, the files to check in the same order; nothing when the project keeps no relics
 */
[[nodiscard]] std::optional<std::vector<std::vector<std::filesystem::path>>>
findUnchecked(Project& project, std::vector<CheckedFiles> const& checks);

/**
 * @brief Remembers that checks have nothing to say about files, for later runs of any process.
 *
 * @param project The project the files were checked in
 * @param checks The checks with the files that are clean, including those that were known to be
 * @return Nothing on success, or why it could not be saved
 */
[[nodiscard]] std::expected<void, std::string>
rememberClean(Project& project, std::vector<CheckedFiles> const& checks);

}  // namespace vibe::analysis
