#include "analysis/clean_files.hpp"

#include "analysis/project.hpp"
#include "context/declaration_digests.hpp"
#include "core/execution.hpp"
#include "core/profile.hpp"
#include "relic/scan_key.hpp"
#include "relic/store.hpp"
#include "util/checksum.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <functional>
#include <optional>
#include <ranges>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace vibe::analysis {
namespace {

using Marks = std::vector<std::vector<std::optional<std::uint64_t>>>;

// One mark for each file of each check; none for a file that cannot be read.
std::optional<Marks>
marksOf(Project& project, relic::Store const& store, std::vector<CheckedFiles> const& checks)
{
    auto const build = relic::buildIdentity();
    if (!build.has_value())
        return std::nullopt;

    // Checks share most files, so each file is hashed only once.
    auto const usesDeclarations = std::ranges::any_of(checks, &CheckedFiles::usesDeclarations);
    auto const* digests = usesDeclarations ? &project.declarationDigests() : nullptr;
    auto const files = checks
        | std::views::transform(&CheckedFiles::files)
        | std::views::join
        | std::views::transform([](std::filesystem::path const& file) { return file.string(); })
        | std::ranges::to<std::unordered_set>()
        | std::ranges::to<std::vector>();
    std::vector<std::optional<std::string>> byText(files.size());
    std::vector<std::uint64_t> byDeclarations(files.size());
    core::parallelFor(files.size(), [&](std::size_t index) {
        auto const source = project.source(files[index]);
        if (!source.has_value())
            return;

        // Every checkout of the project has the same relative paths.
        auto const path = std::filesystem::path(fileKey(files[index])).lexically_relative(store.root());
        byText[index] = std::format("{}\n{}\n{:x}", *build, path.generic_string(), util::checksum(source->get()));
        if (digests != nullptr)
            byDeclarations[index] = digests->of(source->get());
    });

    auto const indexes = files
        | std::views::enumerate
        | std::views::transform([](auto const& entry) {
                             auto const& [index, file] = entry;
                             return std::pair(file, static_cast<std::size_t>(index));
                         })
        | std::ranges::to<std::unordered_map>();
    auto const markAll = [&](CheckedFiles const& check) {
        auto const identity = util::checksum(check.check);
        auto const mark = [&](std::filesystem::path const& file) {
            auto const index = indexes.at(file.string());
            auto const declarations = check.usesDeclarations ? byDeclarations[index] : 0;

            return byText[index].transform([&](std::string const& text) {
                return util::checksum(std::format("{}\n{:x}\n{:x}", text, identity, declarations));
            });
        };

        return check.files | std::views::transform(mark) | std::ranges::to<std::vector>();
    };

    return checks | std::views::transform(markAll) | std::ranges::to<std::vector>();
}

}  // namespace

std::optional<std::vector<std::vector<std::filesystem::path>>>
findUnchecked(Project& project, std::vector<CheckedFiles> const& checks)
{
    core::profile::Timer const timer("find unchecked files (wall)");
    auto const& store = project.relics();
    if (!store.has_value())
        return std::nullopt;

    auto const marks = marksOf(project, *store, checks);
    if (!marks.has_value())
        return std::nullopt;

    auto const clean = std::unordered_set(std::from_range, store->loadMarks());
    auto const select = [&](auto const& entry) {
        auto const& [check, marksOfCheck] = entry;
        auto const isUnchecked = [&](auto const& file) {
            auto const& mark = std::get<1>(file);
            return !mark.has_value() || !clean.contains(*mark);
        };

        return std::views::zip(check.files, marksOfCheck)
            | std::views::filter(isUnchecked)
            | std::views::keys
            | std::ranges::to<std::vector<std::filesystem::path>>();
    };

    return std::views::zip(checks, *marks) | std::views::transform(select) | std::ranges::to<std::vector>();
}

std::expected<void, std::string>
rememberClean(Project& project, std::vector<CheckedFiles> const& checks)
{
    static constexpr auto kNoRelics = "the project keeps no relics";
    static constexpr auto kUnknownBuild = "the executable of Vibe is unknown";

    core::profile::Timer const timer("remember clean files (wall)");
    auto const& store = project.relics();
    if (!store.has_value())
        return std::unexpected(kNoRelics);

    auto const marks = marksOf(project, *store, checks);
    if (!marks.has_value())
        return std::unexpected(kUnknownBuild);

    auto made = *marks
        | std::views::join
        | std::views::filter(&std::optional<std::uint64_t>::has_value)
        | std::views::transform([](auto const& mark) { return mark.value(); })
        | std::ranges::to<std::vector>();
    auto const known = std::unordered_set(std::from_range, store->loadMarks());
    if (std::ranges::all_of(made, [&](std::uint64_t mark) { return known.contains(mark); }))
        return {};

    return store->saveMarks(std::move(made));
}

}  // namespace vibe::analysis
