#pragma once

#include "live/file_watch.hpp"
#include "live/message_reader.hpp"

#include <chrono>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace vibe::live {

/**
 * @brief Something that happened outside of Vibe.
 */
struct Event {
    /**
     * @brief The kinds of events.
     */
    enum class Kind : std::uint8_t {
        Message,  ///< A message arrived.
        Changed,  ///< Watched files were edited, added, or removed.
        Closed,   ///< The input ended, so no more messages come.
    };

    /**
     * @brief What happened.
     */
    Kind kind{};

    /**
     * @brief The text of a message.
     */
    std::string text;

    /**
     * @brief The absolute paths of changed files, sorted.
     */
    std::vector<std::filesystem::path> files;

    /**
     * @brief Compares all fields.
     *
     * @return Whether both events are the same
     */
    bool
    operator==(Event const&) const = default;
};

/**
 * @brief Waits for messages and file changes, one event at a time, without threads.
 */
class EventSource {
public:
    /**
     * @brief Starts with the given sources.
     *
     * @param messages The input to read messages from, if any
     * @param watch The files to watch, if any
     */
    EventSource(std::optional<MessageReader> messages, std::optional<FileWatch> watch);

    /**
     * @brief Waits for the next event.
     *
     * Messages come first. The files are looked at once a second, or up to every five seconds when a look takes long,
     * and only while this function runs. After the input has ended, every call returns `Event::Kind::Closed`.
     *
     * @param timeout How long to wait at most; zero only takes what is already there, nothing waits for any time
     * @return The event, nothing when the time is up, or why the input is not a message
     */
    std::expected<std::optional<Event>, std::string>
    next(std::optional<std::chrono::milliseconds> timeout);

private:
    using Clock = std::chrono::steady_clock;

    std::vector<std::filesystem::path>
    checkFiles(FileWatch& watch);

    std::optional<MessageReader> messages_;
    std::optional<FileWatch> watch_;
    Clock::time_point nextCheck_;
};

}  // namespace vibe::live
