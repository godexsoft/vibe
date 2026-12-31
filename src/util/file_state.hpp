#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>

namespace vibe::util {

/**
 * @brief What the file system tells about a file's content without reading it.
 */
struct FileState {
    /**
     * @brief The size in bytes.
     */
    std::uint64_t size{};

    /**
     * @brief When the content was last modified, in nanoseconds since the epoch; programs can set this freely.
     */
    std::int64_t modifiedNanoseconds{};

    /**
     * @brief When the content or its metadata last changed, in nanoseconds since the epoch; only the system sets this.
     */
    std::int64_t changedNanoseconds{};

    /**
     * @brief The inode, which differs when another file took this one's place.
     */
    std::uint64_t inode{};

    /**
     * @brief Compares all fields.
     *
     * @return Whether both states are the same
     */
    bool
    operator==(FileState const&) const = default;
};

/**
 * @brief Reads the state of a file, following symbolic links.
 *
 * @param path The file
 * @return The state, or nothing when @p path is not a readable regular file
 */
std::optional<FileState>
fileState(std::filesystem::path const& path);

/**
 * @brief Whether a file changed so shortly before a moment that a later edit could leave its state the same.
 *
 * File systems advance their clocks in steps, so two edits within one step look like one.
 *
 * @param state The state of the file
 * @param moment When the state was read
 * @return Whether the state does not identify the content reliably
 */
bool
isRecent(FileState const& state, std::chrono::system_clock::time_point moment);

}  // namespace vibe::util
