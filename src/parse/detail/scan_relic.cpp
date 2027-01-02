#include "parse/detail/scan_relic.hpp"

#include "core/execution.hpp"
#include "core/profile.hpp"
#include "core/types.hpp"
#include "core/warnings.hpp"
#include "parse/detail/scanned_file.hpp"
#include "parse/source_processing.hpp"
#include "relic/file_scan.hpp"
#include "relic/saved_scan.hpp"
#include "relic/scan_key.hpp"
#include "relic/store.hpp"
#include "util/checksum.hpp"
#include "util/file_io.hpp"
#include "util/monadic_pipe.hpp"  // IWYU pragma: keep
#include "util/treesitter.hpp"

#include <fn/transform.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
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
constexpr auto kForeignFileError = "a file does not belong to the project";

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

}  // namespace

ScanRelic::ScanRelic(relic::Store store, SourceProcessingOptions options, relic::ScanRequest request, std::string build)
    : store_(std::move(store))
    , options_(std::move(options))
    , request_(std::move(request))
    , build_(std::move(build))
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

    auto request = requestOf(files, options);
    auto const isOwn = core::isTrueForAll(request.files.size(), [&](std::size_t index) {
        return options.relics->contains(request.files[index]);
    });
    if (!isOwn)
        return std::unexpected(kForeignFileError);

    return ScanRelic(*options.relics, options, std::move(request), std::move(*build));
}

bool
ScanRelic::isSaved(std::vector<std::uint64_t> const& textHashes) const
{
    return store_.has(keyOf(textHashes));
}

std::optional<ProcessedSources>
ScanRelic::load() const
{
    core::profile::Timer const timer("load relic (wall)");
    std::vector<ProcessedFile> kept;
    auto const isCurrent = [&](relic::ScanState const& state) {
        if (state.build != build_)
            return false;

        auto files = readKeptFiles(state.files);
        if (!files.has_value())
            return false;

        kept = std::move(*files);

        return true;
    };

    return store_.load(request_, isCurrent) | fn::transform([&](relic::SavedScan saved) {
               std::ranges::for_each(saved.warnings, core::warn);
               return ProcessedSources{.context = std::move(saved.context), .files = std::move(kept)};
           });
}

relic::FileScans
ScanRelic::loadFiles(std::vector<std::uint64_t> const& textHashes) const
{
    core::profile::Timer const timer("load files of a relic (wall)");

    return store_.loadFiles(keyOf(textHashes));
}

std::expected<void, std::string>
ScanRelic::save(Context const& context, std::vector<ScannedFile const*> const& files) const
{
    core::profile::Timer const timer("save relic (wall)");
    std::vector<std::string> encoded(files.size());
    core::parallelFor(files.size(), [&](std::size_t index) {
        encoded[index] = relic::encodeFileScan(files[index]->context, files[index]->warnings);
    });

    auto const warnings = files
        | std::views::transform([](ScannedFile const* file) -> auto const& { return file->warnings; })
        | std::views::join
        | std::ranges::to<std::vector>();
    auto const textHashes = files
        | std::views::transform([](ScannedFile const* file) { return file->textHash; })
        | std::ranges::to<std::vector>();

    return store_.save(keyOf(textHashes), context, warnings, std::move(encoded));
}

relic::ScanKey
ScanRelic::keyOf(std::vector<std::uint64_t> const& textHashes) const
{
    return {.request = request_, .state = {.build = build_, .files = textHashes}};
}

std::optional<std::vector<ProcessedFile>>
ScanRelic::readKeptFiles(std::vector<std::uint64_t> const& textHashes) const
{
    auto const& files = request_.files;
    std::vector<ProcessedFile> kept(files.size());
    auto const isSame = files.size() == textHashes.size() && core::isTrueForAll(files.size(), [&](std::size_t index) {
                            auto const path = std::filesystem::path(files[index]);
                            auto text = util::readFileContents(path);
                            if (!text.has_value() || util::checksum(*text) != textHashes[index])
                                return false;

                            if (isTreeKept(options_, path))
                                kept[index] = {.path = path, .source = std::move(*text)};

                            return true;
                        });
    if (!isSame)
        return std::nullopt;

    // A scan keeps no tree for an empty file.
    std::erase_if(kept, [](ProcessedFile const& file) { return file.source.empty(); });

    auto const isParsed = core::isTrueForAll(kept.size(), [&](std::size_t index) {
        auto tree = parseCpp(SourceText{kept[index].source});
        if (!tree.has_value())
            return false;

        kept[index].tree = std::make_shared<ts::Tree const>(std::move(*tree));

        return true;
    });
    if (!isParsed)
        return std::nullopt;

    return kept;
}

}  // namespace vibe::parse::detail
