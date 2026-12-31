#include "app/relics_command.hpp"

#include "app/app_error.hpp"
#include "app/command_line.hpp"
#include "core/execution.hpp"
#include "lua/lua_script_runner.hpp"
#include "relic/scan_key.hpp"
#include "relic/store.hpp"
#include "util/checksum.hpp"
#include "util/file_io.hpp"
#include "util/monadic_pipe.hpp"  // IWYU pragma: keep
#include "util/output.hpp"

#include <fn/transform.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <functional>
#include <numeric>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

namespace vibe::app {
namespace {

constexpr auto kNoRelics = "No relics for this project.";
constexpr auto kCurrent = "current";
constexpr auto kOtherBuild = "saved by another build of Vibe";
constexpr auto kDamaged = "damaged";
constexpr auto kFile = "file";
constexpr auto kRelic = "relic";
constexpr auto kPlural = "s";
constexpr auto kNothing = "";
constexpr auto kCurrentDirectory = ".";

std::string
megabytes(std::uintmax_t bytes)
{
    static constexpr auto kMegabyte = 1e6;
    return std::format("{:.1f} MB", static_cast<double>(bytes) / kMegabyte);
}

std::string
counted(std::size_t count, std::string_view noun)
{
    return std::format("{} {}{}", count, noun, count == 1 ? kNothing : kPlural);
}

std::string
freshness(relic::ScanKey const& key)
{
    if (key.state.build != relic::buildIdentity())
        return kOtherBuild;

    std::vector<std::uint8_t> changed(key.request.files.size());
    core::parallelFor(changed.size(), [&](std::size_t index) {
        auto const path = std::filesystem::path(key.request.workingDirectory) / key.request.files[index];
        auto const hash = util::readFileContents(path) | fn::transform(util::checksum);
        changed[index] = hash == key.state.files.at(index) ? 0 : 1;
    });
    auto const count = std::accumulate(changed.begin(), changed.end(), 0uz);

    return count == 0 ? kCurrent : std::format("{} changed", counted(count, kFile));
}

// The deepest directory that contains every scanned file, as seen from the project.
std::string
scannedDirectory(relic::ScanRequest const& request, std::filesystem::path const& root)
{
    auto const directoryOf = [&](std::string const& file) {
        return (std::filesystem::path(request.workingDirectory) / file).lexically_normal().parent_path();
    };
    if (request.files.empty())
        return kCurrentDirectory;

    auto common = directoryOf(request.files.front());
    for (auto const& directory : request.files | std::views::transform(directoryOf)) {
        auto const shared = std::ranges::mismatch(common, directory).in1;
        common = std::accumulate(common.begin(), shared, std::filesystem::path{}, std::divides{});
    }

    auto const relative = common.lexically_relative(root);

    return relative.empty() ? common.string() : relative.string();
}

std::string
describe(relic::Summary const& relic, std::filesystem::path const& root)
{
    if (!relic.key.has_value())
        return std::format("{}: {}", megabytes(relic.bytes), kDamaged);

    return std::format(
        "{} in {}, {}: {}",
        counted(relic.key->request.files.size(), kFile),
        scannedDirectory(relic.key->request, root),
        megabytes(relic.bytes),
        freshness(*relic.key)
    );
}

void
printProject(relic::Store const& store)
{
    output::print(std::format("Project: {}", store.root().string()));
    output::print(std::format("Relics: {}", store.directory().string()));
}

}  // namespace

std::expected<lua::ScriptOutcome, AppError>
execute(RelicsCommand const& /*command*/)
{
    auto const store = relic::Store::open();
    if (not store.has_value())
        return std::unexpected(AppError{store.error()});

    printProject(*store);
    auto const relics = store->list();
    if (relics.empty()) {
        output::print(kNoRelics);
        return lua::ScriptOutcome::Passed;
    }

    for (auto const& relic : relics)
        output::print(describe(relic, store->root()));

    return lua::ScriptOutcome::Passed;
}

std::expected<lua::ScriptOutcome, AppError>
execute(RelicsPurgeCommand const& /*command*/)
{
    auto const store = relic::Store::open();
    if (not store.has_value())
        return std::unexpected(AppError{store.error()});

    printProject(*store);
    auto const purged = store->purge();
    if (not purged.has_value())
        return std::unexpected(AppError{purged.error()});

    output::print(
        purged->count == 0 ? kNoRelics
                           : std::format("Purged {}, {}", counted(purged->count, kRelic), megabytes(purged->bytes))
    );

    return lua::ScriptOutcome::Passed;
}

}  // namespace vibe::app
