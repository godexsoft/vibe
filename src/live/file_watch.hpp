#pragma once

#include "core/types.hpp"
#include "util/file_state.hpp"
#include "util/pattern_string.hpp"

#include <chrono>
#include <expected>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace vibe::live {

/**
 * @brief Finds the files that changed between two looks at some directories.
 *
 * It compares sizes and times, and does not read the files.
 */
class FileWatch {
public:
    /**
     * @brief Tells the current time, in the clock that file times use.
     */
    using Now = std::function<std::chrono::system_clock::time_point()>;

    /**
     * @brief Starts from the current files.
     *
     * @param directories The directories to search
     * @param patterns Regular expressions matched against file paths
     * @param now The clock that tells how long ago a file changed
     * @return The watch, or why the files cannot be listed
     */
    static std::expected<FileWatch, std::string>
    start(
        std::vector<DirectoryPath> directories,
        std::vector<util::PatternString> patterns,
        Now now = std::chrono::system_clock::now
    );

    /**
     * @brief Looks at the files again.
     *
     * A file that changed a moment ago is left for the next look, since it may still be written. A look that fails, for
     * example because a directory disappears meanwhile, finds nothing, and the next one compares with the same state.
     *
     * @return The absolute paths of the files that were edited, added, or removed since they were last reported, sorted
     */
    std::vector<std::filesystem::path>
    check();

    /**
     * @brief Whether the last look left a file for the next one.
     *
     * @return Whether a change is known but not reported yet
     */
    [[nodiscard]] bool
    hasPending() const;

private:
    /**
     * @brief The last reported state by path; nothing for a file that was too recent to rely on its state.
     */
    using States = std::unordered_map<std::string, std::optional<util::FileState>>;

    FileWatch(std::vector<DirectoryPath> directories, std::vector<util::PatternString> patterns, Now now);

    [[nodiscard]] std::expected<States, std::string>
    look() const;

    std::vector<DirectoryPath> directories_;
    std::vector<util::PatternString> patterns_;
    Now now_;
    States known_;
    bool hasPending_{};
};

}  // namespace vibe::live
