#include "parse/detail/scan_relic.hpp"

#include "core/execution.hpp"
#include "core/profile.hpp"
#include "core/types.hpp"
#include "core/warnings.hpp"
#include "parse/detail/scanned_file.hpp"
#include "parse/source_processing.hpp"
#include "relic/scan_key.hpp"
#include "relic/store.hpp"
#include "util/file_io.hpp"
#include "util/file_state.hpp"
#include "util/treesitter.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <format>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

namespace vibe::parse::detail {
namespace {

constexpr auto kNoStoreError = "relics are not used";
constexpr auto kUnknownBuildError = "the executable of Vibe is unknown";
constexpr auto kForeignFileError = "'{}' is not a readable file of the project";
constexpr auto kRecentChangeError = "a file changed a moment ago";

relic::ScanRequest
requestOf(std::vector<SourceFile> const& files, SourceProcessingOptions const& options)
{
    // An option that changes the merged context must be part of the request.
    return {
        .workingDirectory = std::filesystem::current_path().string(),
        .markdownRoot = options.markdownRoot.string(),
        .distributeGroupDocs = options.distributeGroupDocs,
        .resolveDocumentation = options.resolveDocumentation,
        .files = files
            | std::views::transform([](SourceFile const& file) { return file.value_of().string(); })
            | std::ranges::to<std::vector>(),
    };
}

std::expected<std::vector<util::FileState>, std::string>
statesOf(std::vector<std::string> const& files, relic::Store const& store)
{
    std::vector<std::optional<util::FileState>> states(files.size());
    core::parallelFor(files.size(), [&](std::size_t index) {
        if (store.contains(files[index]))
            states[index] = util::fileState(files[index]);
    });

    std::vector<util::FileState> known;
    for (auto const& [file, state] : std::views::zip(files, states)) {
        if (!state.has_value())
            return std::unexpected(std::format(kForeignFileError, file));

        known.push_back(*state);
    }

    return known;
}

}  // namespace

ScanRelic::ScanRelic(
    relic::Store store,
    SourceProcessingOptions options,
    relic::ScanKey key,
    std::chrono::system_clock::time_point time
)
    : store_(std::move(store))
    , options_(std::move(options))
    , key_(std::move(key))
    , time_(time)
{
}

std::expected<ScanRelic, std::string>
ScanRelic::identify(std::vector<SourceFile> const& files, SourceProcessingOptions const& options)
{
    if (!options.relics.has_value())
        return std::unexpected(kNoStoreError);

    auto build = relic::buildIdentity();
    if (!build.has_value())
        return std::unexpected(kUnknownBuildError);

    auto const time = std::chrono::system_clock::now();
    auto request = requestOf(files, options);

    return statesOf(request.files, *options.relics).transform([&](std::vector<util::FileState> states) {
        return ScanRelic(
            *options.relics,
            options,
            {.request = std::move(request), .state = {.build = std::move(*build), .files = std::move(states)}},
            time
        );
    });
}

bool
ScanRelic::isSaved() const
{
    return store_.has(key_);
}

std::optional<ProcessedSources>
ScanRelic::load() const
{
    core::profile::Timer const timer("load relic (wall)");
    auto saved = store_.load(key_);
    if (!saved.has_value())
        return std::nullopt;

    auto kept = parseKeptFiles();
    if (!kept.has_value())
        return std::nullopt;

    std::ranges::for_each(saved->warnings, core::warn);

    return ProcessedSources{.context = std::move(saved->context), .files = std::move(*kept)};
}

std::expected<void, std::string>
ScanRelic::save(Context const& context, std::vector<std::string> const& warnings) const
{
    core::profile::Timer const timer("save relic (wall)");
    auto const isRecent = [&](util::FileState const& state) { return util::isRecent(state, time_); };
    auto const isCurrent = [&] { return statesOf(key_.request.files, store_) == key_.state.files; };
    if (std::ranges::any_of(key_.state.files, isRecent) || !isCurrent())
        return std::unexpected(kRecentChangeError);

    return store_.save(key_, context, warnings);
}

std::optional<std::vector<ProcessedFile>>
ScanRelic::parseKeptFiles() const
{
    auto const& files = key_.request.files;
    std::vector<ProcessedFile> kept(files.size());
    std::atomic_bool isIntact{true};
    core::parallelFor(files.size(), [&](std::size_t index) {
        auto const path = std::filesystem::path(files[index]);

        // A scan keeps no tree for an empty file.
        if (!isTreeKept(options_, path) || key_.state.files[index].size == 0)
            return;

        auto source = util::readFileContents(path);
        auto tree = source.and_then([](std::string const& text) { return parseCpp(SourceText{text}); });
        if (!tree.has_value() || util::fileState(path) != key_.state.files[index]) {
            isIntact = false;
            return;
        }

        kept[index] = {
            .path = path,
            .source = std::move(*source),
            .tree = std::make_shared<ts::Tree const>(std::move(*tree)),
        };
    });

    if (!isIntact)
        return std::nullopt;

    std::erase_if(kept, [](ProcessedFile const& file) { return file.tree == nullptr; });

    return kept;
}

}  // namespace vibe::parse::detail
