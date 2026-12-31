#include "live/event_source.hpp"

#include "live/file_watch.hpp"
#include "live/message_reader.hpp"

#include <algorithm>
#include <chrono>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace vibe::live {
namespace {

using namespace std::chrono_literals;

constexpr auto kCheckInterval = 1s;
constexpr auto kLongestCheckInterval = 5s;

// Looking at the files takes about one part in this many of the time, unless that would delay changes for too long.
constexpr auto kCheckShare = 50;

}  // namespace

EventSource::EventSource(std::optional<MessageReader> messages, std::optional<FileWatch> watch)
    : messages_(std::move(messages))
    , watch_(std::move(watch))
    , nextCheck_(Clock::now() + kCheckInterval)
{
}

std::expected<std::optional<Event>, std::string>
EventSource::next(std::optional<std::chrono::milliseconds> timeout)
{
    auto const end = timeout.transform([](std::chrono::milliseconds duration) { return Clock::now() + duration; });

    // The first round only takes what is there; later ones wait.
    auto pause = std::optional(0ms);
    while (true) {
        if (messages_.has_value()) {
            messages_->read(pause);
            auto message = messages_->take();
            if (!message.has_value())
                return std::unexpected(std::move(message).error());

            if (message->has_value())
                return Event{.kind = Event::Kind::Message, .text = std::move(**message)};

            if (messages_->isClosed())
                return Event{.kind = Event::Kind::Closed};
        } else {
            wait(pause);
        }

        if (watch_.has_value() && Clock::now() >= nextCheck_) {
            if (auto files = checkFiles(*watch_); !files.empty())
                return Event{.kind = Event::Kind::Changed, .files = std::move(files)};
        }

        auto const now = Clock::now();
        if (end.has_value() && now >= *end)
            return std::nullopt;

        auto const wake = watch_.has_value() ? std::optional(std::min(nextCheck_, end.value_or(nextCheck_))) : end;
        pause = wake.transform([&](Clock::time_point moment) {
            return std::max(std::chrono::ceil<std::chrono::milliseconds>(moment - now), 0ms);
        });
    }
}

std::vector<std::filesystem::path>
EventSource::checkFiles(FileWatch& watch)
{
    auto const start = Clock::now();
    auto files = watch.check();
    auto const stop = Clock::now();
    auto const interval =
        std::clamp<Clock::duration>((stop - start) * kCheckShare, kCheckInterval, kLongestCheckInterval);
    nextCheck_ = stop + (watch.hasPending() ? kCheckInterval : interval);

    return files;
}

}  // namespace vibe::live
