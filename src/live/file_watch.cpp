#include "live/file_watch.hpp"

#include "core/types.hpp"
#include "util/file_pattern.hpp"
#include "util/file_state.hpp"
#include "util/pattern_string.hpp"

#include <algorithm>
#include <chrono>
#include <expected>
#include <filesystem>
#include <optional>
#include <ranges>
#include <string>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vibe::live {

FileWatch::FileWatch(std::vector<DirectoryPath> directories, std::vector<util::PatternString> patterns)
    : directories_(std::move(directories))
    , patterns_(std::move(patterns))
{
}

std::expected<FileWatch, std::string>
FileWatch::start(std::vector<DirectoryPath> directories, std::vector<util::PatternString> patterns)
{
    // Listing the files here reports a missing directory or an invalid pattern, which later looks pass over.
    if (auto const files = util::findAbsoluteSourceFiles(directories, patterns); !files.has_value())
        return std::unexpected(files.error());

    FileWatch watch(std::move(directories), std::move(patterns));
    auto states = watch.look();
    if (!states.has_value())
        return std::unexpected(std::move(states).error());

    watch.known_ = std::move(*states);

    return watch;
}

std::vector<std::filesystem::path>
FileWatch::check()
{
    auto states = look();
    if (!states.has_value())
        return {};

    hasPending_ = std::ranges::any_of(*states, [](auto const& entry) { return !entry.second.has_value(); });
    std::vector<std::filesystem::path> changed;
    for (auto& [path, state] : *states) {
        auto const known = known_.find(path);
        if (!state.has_value()) {
            // Keep the difference for the next look.
            state = known == known_.end() ? std::nullopt : known->second;
        } else if (known == known_.end() || known->second != state) {
            changed.emplace_back(path);
        }
    }

    for (auto const& path : known_ | std::views::keys) {
        if (!states->contains(path))
            changed.emplace_back(path);
    }

    known_ = std::move(*states);
    std::ranges::sort(changed);

    return changed;
}

bool
FileWatch::hasPending() const
{
    return hasPending_;
}

std::expected<FileWatch::States, std::string>
FileWatch::look() const
{
    auto const present = directories_
        | std::views::filter([](DirectoryPath const& directory) {
                             std::error_code error;
                             return std::filesystem::is_directory(directory.value_of(), error);
                         })
        | std::ranges::to<std::vector>();
    if (present.empty())
        return States{};

    auto const files = util::findAbsoluteSourceFiles(present, patterns_);
    if (!files.has_value())
        return std::unexpected(files.error());

    // One thread is as fast as many here, because the system answers only one at a time.
    States states;
    states.reserve(files->size());
    for (auto const& file : *files) {
        auto const moment = std::chrono::system_clock::now();
        auto state = util::fileState(file.value_of());
        if (state.has_value() && util::isRecent(*state, moment))
            state.reset();

        states.emplace(file.value_of().string(), state);
    }

    return states;
}

}  // namespace vibe::live
