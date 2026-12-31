#pragma once

#include <chrono>
#include <optional>
#include <string>

/**
 * @brief Tells a running Vibe about input and changed files.
 * @ingroup vibe_live
 */
namespace vibe::live {

/**
 * @brief Reads text from a file descriptor as it arrives.
 */
class InputReader {
public:
    /**
     * @brief Reads from an open file descriptor, which stays open.
     *
     * @param descriptor The file descriptor; nothing else may read from it
     */
    explicit InputReader(int descriptor);

    /**
     * @brief Waits for input and reads what is there.
     *
     * @param timeout How long to wait at most; nothing waits until there is input
     * @return Some bytes of the input, which can start and end anywhere, or nothing when none came or the input ended
     */
    std::optional<std::string>
    read(std::optional<std::chrono::milliseconds> timeout);

    /**
     * @brief Whether the input has ended.
     *
     * @return Whether there is no more input to read
     */
    [[nodiscard]] bool
    isClosed() const;

private:
    int descriptor_;
    bool isClosed_{};
};

}  // namespace vibe::live
