#pragma once

#include <chrono>
#include <cstddef>
#include <expected>
#include <optional>
#include <string>

/**
 * @brief Tells a running Vibe about editor messages and changed files.
 * @ingroup vibe_live
 */
namespace vibe::live {

/**
 * @brief Reads messages in the format of the Language Server Protocol: a `Content-Length` header, an empty line, and
 * the text.
 */
class MessageReader {
public:
    /**
     * @brief Reads from an open file descriptor, which stays open.
     *
     * @param descriptor The file descriptor; nothing else may read from it
     */
    explicit MessageReader(int descriptor);

    /**
     * @brief Takes the next message out of the input that was read so far.
     *
     * @return The text of the message, nothing when it is not complete yet, or why the input is not a message
     */
    std::expected<std::optional<std::string>, std::string>
    take();

    /**
     * @brief Waits for input and reads what is there.
     *
     * @param timeout How long to wait at most; nothing waits until there is input
     */
    void
    read(std::optional<std::chrono::milliseconds> timeout);

    /**
     * @brief Whether the input has ended; complete messages can still be taken.
     *
     * @return Whether there is no more input to read
     */
    [[nodiscard]] bool
    isClosed() const;

private:
    int descriptor_;
    bool isClosed_{};
    std::string input_;
    std::optional<std::size_t> length_;
};

/**
 * @brief Waits without reading input.
 *
 * @param timeout How long to wait, nothing for any time; a signal can end it early
 */
void
wait(std::optional<std::chrono::milliseconds> timeout);

}  // namespace vibe::live
