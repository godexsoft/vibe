#include "live/event_source.hpp"

#include "core/execution.hpp"
#include "live/file_watch.hpp"
#include "live/input_reader.hpp"

#include <exec/timed_scheduler.hpp>
#include <stdexec/execution.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <optional>
#include <utility>
#include <vector>

namespace vibe::live {
namespace {

using namespace std::chrono_literals;

constexpr auto kLongestCheckInterval = 5000ms;

// Looking at the files takes about one part in this many of the time, unless that would delay changes for too long.
constexpr auto kCheckShare = 50;

void
wait(std::chrono::milliseconds duration)
{
    stdexec::sync_wait(exec::schedule_after(core::ExecutionContext::getInstance().timer(), duration));
}

}  // namespace

EventSource::EventSource(
    std::optional<InputReader> input,
    std::optional<FileWatch> watch,
    std::chrono::milliseconds checkInterval
)
    : input_(input)
    , watch_(std::move(watch))
    , checkInterval_(checkInterval)
    , nextCheck_(Clock::now() + checkInterval)
{
}

std::optional<Event>
EventSource::next(std::optional<std::chrono::milliseconds> timeout)
{
    auto const end = timeout.transform([](std::chrono::milliseconds duration) { return Clock::now() + duration; });

    // The first round only takes what is there; later ones wait.
    auto pause = std::optional(0ms);
    while (true) {
        if (input_.has_value()) {
            if (auto text = input_->read(pause); text.has_value())
                return Event{.kind = Event::Kind::Input, .text = std::move(*text)};

            if (input_->isClosed())
                return Event{.kind = Event::Kind::Closed};
        } else if (pause != 0ms) {
            wait(pause.value_or(checkInterval_));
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
    auto const interval = std::clamp<Clock::duration>(
        (stop - start) * kCheckShare, checkInterval_, std::max(checkInterval_, kLongestCheckInterval)
    );
    nextCheck_ = stop + (watch.hasPending() ? checkInterval_ : interval);

    return files;
}

}  // namespace vibe::live
