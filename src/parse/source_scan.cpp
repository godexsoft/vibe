#include "parse/source_scan.hpp"

#include "context/context_merger.hpp"
#include "core/execution.hpp"
#include "core/profile.hpp"
#include "core/types.hpp"
#include "parse/detail/scan_relic.hpp"
#include "parse/detail/scanned_file.hpp"
#include "parse/source_processing.hpp"
#include "relic/file_scan.hpp"
#include "util/checksum.hpp"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <expected>
#include <filesystem>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace vibe::parse {
namespace {

constexpr auto kNoContextsError = "No valid contexts extracted from provided files";
constexpr auto kTextFormat = "{}";

}  // namespace

SourceScan::SourceScan(SourceProcessingOptions options)
    : options_(std::move(options))
{
}

std::expected<std::optional<SourceUpdate>, std::string>
SourceScan::update(std::vector<SourceFile> const& files, std::vector<std::filesystem::path> const& touched)
{
    auto result = [&] -> std::expected<std::optional<SourceUpdate>, std::string> {
        try {
            return scan(files, touched);
        } catch (std::exception const& e) {
            return std::unexpected(e.what());
        }
    }();
    if (!result.has_value())
        scanned_.clear();

    return result;
}

std::expected<std::optional<SourceUpdate>, std::string>
SourceScan::scan(std::vector<SourceFile> const& files, std::vector<std::filesystem::path> const& touched)
{
    auto const names = touched
        | std::views::transform([](std::filesystem::path const& path) { return path.string(); })
        | std::ranges::to<std::unordered_set>();
    std::vector<Result> results(files.size());
    if (scanned_.empty()) {
        core::profile::Timer const timer("files (wall)");
        results = scanAll(files);
    } else {
        core::profile::Timer const timer("files (wall)");
        core::parallelFor(files.size(), [&](std::size_t index) {
            auto const& path = files[index].value_of();
            auto const known = scanned_.find(path.string());
            if (known != scanned_.end() && !names.contains(known->first))
                return;

            auto source = detail::readSource(path);
            if (!source.has_value()) {
                results[index] = std::unexpected(std::move(source).error());
            } else if (known == scanned_.end() || known->second.textHash != util::checksum(*source)) {
                results[index] = detail::scanFile(path, std::move(*source), options_);
            }
        });
    }

    auto const failures = results
        | std::views::filter([](Result const& result) { return !result.has_value(); })
        | std::views::transform([](Result const& result) { return result.error(); })
        | std::ranges::to<std::vector>();
    if (!failures.empty()) {
        std::ranges::for_each(failures, [](std::string const& error) { spdlog::warn(kTextFormat, error); });
        return std::unexpected(failures.front());
    }

    auto const present = files
        | std::views::transform([](SourceFile const& file) { return file.value_of().string(); })
        | std::ranges::to<std::unordered_set>();
    auto const dropped = std::erase_if(scanned_, [&](auto const& entry) { return !present.contains(entry.first); });
    SourceUpdate update;
    for (auto&& [file, result] : std::views::zip(files, results)) {
        if (!result->has_value())
            continue;

        auto& fresh = **result;
        update.changed.push_back(file.value_of());
        if (fresh.kept.tree != nullptr)
            update.sources.files.push_back(std::exchange(fresh.kept, {}));

        scanned_.insert_or_assign(file.value_of().string(), std::move(fresh));
    }

    if (update.changed.empty() && dropped == 0)
        return std::nullopt;

    auto merged = merge(files);
    if (!merged.has_value())
        return std::unexpected(std::move(merged).error());

    update.sources.context = std::move(*merged);

    return update;
}

std::vector<SourceScan::Result>
SourceScan::scanAll(std::vector<SourceFile> const& files) const
{
    std::vector<Result> results(files.size());
    std::vector<std::expected<std::string, std::string>> sources(files.size());
    std::vector<std::uint64_t> hashes(files.size());
    core::parallelFor(files.size(), [&](std::size_t index) {
        sources[index] = detail::readSource(files[index].value_of());
        if (sources[index].has_value())
            hashes[index] = util::checksum(*sources[index]);
    });

    relic::FileScans known;
    if (std::ranges::all_of(sources, [](auto const& source) { return source.has_value(); })) {
        if (auto const relic = detail::ScanRelic::identify(files, options_); relic.has_value())
            known = relic->loadFiles(hashes);
    }

    core::parallelFor(files.size(), [&](std::size_t index) {
        auto const& path = files[index].value_of();
        auto source = std::exchange(sources[index], {});
        if (!source.has_value()) {
            results[index] = std::unexpected(std::move(source).error());
        } else if (auto const found = known.find(path.string()); found != known.end()) {
            results[index] = detail::restoreFile(path, std::move(*source), std::move(found->second), options_);
        } else {
            results[index] = detail::scanFile(path, std::move(*source), options_);
        }
    });

    return results;
}

std::expected<void, std::string>
SourceScan::save(std::vector<SourceFile> const& files, Context const& context) const
{
    auto const relic = detail::ScanRelic::identify(files, options_);
    if (!relic.has_value())
        return std::unexpected(relic.error());

    auto const hashes = textHashes(files);
    if (relic->isSaved(hashes))
        return {};

    auto const scanned = files
        | std::views::transform([&](SourceFile const& file) { return &scanned_.at(file.value_of().string()); })
        | std::ranges::to<std::vector<detail::ScannedFile const*>>();

    return relic->save(context, scanned);
}

std::vector<std::uint64_t>
SourceScan::textHashes(std::vector<SourceFile> const& files) const
{
    return files
        | std::views::transform([&](SourceFile const& file) { return scanned_.at(file.value_of().string()).textHash; })
        | std::ranges::to<std::vector>();
}

bool
SourceScan::hasText(std::filesystem::path const& path, std::string_view source) const
{
    auto const found = scanned_.find(path.string());

    return found != scanned_.end() && found->second.textHash == util::checksum(source);
}

std::expected<Context, std::string>
SourceScan::merge(std::vector<SourceFile> const& files)
{
    std::vector<Context*> parts;
    for (auto const& file : files) {
        if (auto& context = scanned_.at(file.value_of().string()).context; context.has_value())
            parts.push_back(&*context);
    }

    if (parts.empty())
        return std::unexpected(kNoContextsError);

    // Pages have no source path and keep the order of the files, as in every merge.
    std::ranges::stable_sort(parts, {}, [](Context const* context) -> auto const& { return context->sourcePath; });

    // Merging needs the contexts side by side; they go back to their files afterwards.
    auto contexts = parts
        | std::views::transform([](Context* context) { return std::move(*context); })
        | std::ranges::to<std::vector>();
    core::profile::Timer const timer("merge (wall, with docs)");
    auto merged = ContextMerger::mergeSorted(
        contexts, DistributeGroupDocs{options_.distributeGroupDocs}, ResolveDocs{options_.resolveDocumentation}
    );
    for (auto&& [part, context] : std::views::zip(parts, contexts))
        *part = std::move(context);

    return merged;
}

}  // namespace vibe::parse
