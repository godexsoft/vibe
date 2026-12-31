#include "parse/source_scan.hpp"

#include "context/context_merger.hpp"
#include "core/execution.hpp"
#include "core/profile.hpp"
#include "core/types.hpp"
#include "parse/detail/scan_relic.hpp"
#include "parse/detail/scanned_file.hpp"
#include "parse/source_processing.hpp"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <exception>
#include <expected>
#include <filesystem>
#include <functional>
#include <iterator>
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
constexpr auto kOutdatedError = "a file changed since the last update";
constexpr auto kTextFormat = "{}";

std::size_t
hashOf(std::string_view source)
{
    return std::hash<std::string_view>{}(source);
}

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
    using Result = std::expected<std::optional<detail::ScannedFile>, std::string>;

    auto const names = touched
        | std::views::transform([](std::filesystem::path const& path) { return path.string(); })
        | std::ranges::to<std::unordered_set>();
    std::vector<Result> results(files.size());
    {
        core::profile::Timer const timer("files (wall)");
        core::parallelFor(files.size(), [&](std::size_t index) {
            auto const& path = files[index].value_of();
            auto const known = scanned_.find(path.string());
            if (known != scanned_.end() && !names.contains(known->first))
                return;

            auto source = detail::readSource(path);
            if (!source.has_value()) {
                results[index] = std::unexpected(std::move(source).error());
            } else if (known == scanned_.end() || known->second.textHash != hashOf(*source)) {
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

        std::ranges::copy(fresh.warnings, std::back_inserter(update.warnings));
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

std::expected<void, std::string>
SourceScan::save(std::vector<SourceFile> const& files, Context const& context) const
{
    auto const relic = detail::ScanRelic::identify(files, options_);
    if (!relic.has_value())
        return std::unexpected(relic.error());

    if (relic->isSaved())
        return {};

    std::atomic_bool isCurrent{true};
    core::parallelFor(files.size(), [&](std::size_t index) {
        auto const& path = files[index].value_of();
        auto const source = detail::readSource(path);
        if (!source.has_value() || !hasText(path, *source))
            isCurrent = false;
    });
    if (!isCurrent)
        return std::unexpected(kOutdatedError);

    auto const warnings = files
        | std::views::transform([&](SourceFile const& file) -> auto const& {
                              return scanned_.at(file.value_of().string()).warnings;
                          })
        | std::views::join
        | std::ranges::to<std::vector>();

    return relic->save(context, warnings);
}

bool
SourceScan::hasText(std::filesystem::path const& path, std::string_view source) const
{
    auto const found = scanned_.find(path.string());

    return found != scanned_.end() && found->second.textHash == hashOf(source);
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
