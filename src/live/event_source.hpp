#pragma once

#include "live/file_watch.hpp"
#include "live/input_reader.hpp"

#include <chrono>
#include <cstdint>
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
        Input,    ///< Input arrived.
        Changed,  ///< Watched files were edited, added, or removed.
        Closed,   ///< The input ended.
    };

    /**
     * @brief What happened.
     */
    Kind kind{};

    /**
     * @brief The input that arrived, which can start and end anywhere.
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
 * @brief Waits for input and file changes, one event at a time, without threads.
 */
class EventSource {
public:
    /**
     * @brief Starts with the given sources, of which there must be at least one.
     *
     * @param input The input to read, if any
     * @param watch The files to watch, if any
     * @param checkInterval How often to look at the files
     */
    EventSource(
        std::optional<InputReader> input,
        std::optional<FileWatch> watch,
        std::chrono::milliseconds checkInterval = std::chrono::seconds(1)
    );

    /**
     * @brief Waits for the next event.
     *
     * Input comes first. The files are looked at once per check interval, or up to every five seconds when a look takes
     * long, and only while this function runs. After the input has ended, every call returns `Event::Kind::Closed`.
     *
     * @param timeout How long to wait at most; zero only takes what is already there, nothing waits for any time
     * @return The event, or nothing when the time is up
     */
    std::optional<Event>
    next(std::optional<std::chrono::milliseconds> timeout);

private:
    using Clock = std::chrono::steady_clock;

    std::vector<std::filesystem::path>
    checkFiles(FileWatch& watch);

    std::optional<InputReader> input_;
    std::optional<FileWatch> watch_;
    std::chrono::milliseconds checkInterval_;
    Clock::time_point nextCheck_;
};

}  // namespace vibe::live
