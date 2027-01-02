#include "relic/store.hpp"

#include "core/types.hpp"
#include "relic/detail/cache_directory.hpp"
#include "relic/detail/reader.hpp"
#include "relic/detail/relic_file.hpp"
#include "relic/detail/relic_header.hpp"
#include "relic/detail/writer.hpp"
#include "relic/file_scan.hpp"
#include "relic/saved_scan.hpp"
#include "relic/scan_key.hpp"
#include "util/checksum.hpp"
#include "util/file_io.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <ios>
#include <istream>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace vibe::relic {
namespace {

namespace fs = std::filesystem;

constexpr auto kExtension = ".relic";
constexpr auto kMarksName = "known.marks";
constexpr std::string_view kMarksMagic = "VIBEMRK1";
constexpr auto kMaxMarks = 1'000'000uz;
constexpr auto kParent = "..";
constexpr auto kAbandonedAfter = std::chrono::hours(1);
constexpr auto kNotADirectoryError = "Project root '{}' is not a directory.";
constexpr auto kRemoveError = "Cannot remove '{}': {}";

std::vector<fs::directory_entry>
entriesIn(fs::path const& directory)
{
    try {
        return fs::directory_iterator(directory) | std::ranges::to<std::vector>();
    } catch (fs::filesystem_error const&) {
        // Without relics there is no directory, and one that cannot be read is no better.
        return {};
    }
}

bool
isRelic(fs::directory_entry const& entry)
{
    return entry.path().extension() == kExtension;
}

bool
isMarks(fs::directory_entry const& entry)
{
    return entry.path().filename() == kMarksName;
}

bool
isIncomplete(fs::directory_entry const& entry)
{
    return util::isTemporaryFile(entry.path());
}

std::vector<fs::directory_entry>
relicsByLastUse(fs::path const& directory)
{
    auto const lastUse = [](fs::directory_entry const& entry) {
        std::error_code error;
        auto const time = entry.last_write_time(error);

        return error ? fs::file_time_type::min() : time;
    };
    auto relics = entriesIn(directory) | std::views::filter(isRelic) | std::ranges::to<std::vector>();
    std::ranges::stable_sort(relics, std::greater{}, lastUse);

    return relics;
}

// The write time records the last use, which decides what dropExcess keeps.
void
markUsed(fs::path const& relic)
{
    std::error_code error;
    fs::last_write_time(relic, fs::file_time_type::clock::now(), error);
}

std::uint64_t
checksumOf(std::vector<std::uint64_t> const& marks)
{
    detail::Writer writer;
    writer.write(marks);

    return util::checksum(writer.take());
}

// A damaged header is the same as none.
std::optional<detail::RelicHeader>
readHeaderOf(std::istream& stream)
{
    try {
        return detail::readHeader(stream);
    } catch (std::exception const&) {
        return std::nullopt;
    }
}

}  // namespace

std::expected<Store, std::string>
Store::open(fs::path const& root)
{
    std::error_code error;
    auto const canonical = fs::canonical(root, error);
    if (error || !fs::is_directory(canonical, error))
        return std::unexpected(std::format(kNotADirectoryError, root.string()));

    return detail::cacheDirectory(canonical)
        .transform([&](fs::path const& directory) { return Store(canonical, directory); });
}

Store::Store(fs::path root, fs::path directory)
    : root_(std::move(root))
    , directory_(std::move(directory))
{
}

fs::path const&
Store::root() const
{
    return root_;
}

fs::path const&
Store::directory() const
{
    return directory_;
}

bool
Store::contains(fs::path const& file) const
{
    std::error_code error;
    auto const canonical = fs::weakly_canonical(file, error);
    if (error)
        return false;

    auto const relative = canonical.lexically_relative(root_);

    return !relative.empty() && *relative.begin() != kParent;
}

std::optional<SavedScan>
Store::load(ScanKey const& key) const
{
    return load(key.request, [&](ScanState const& state) { return state == key.state; });
}

std::optional<SavedScan>
Store::load(ScanRequest const& request, std::function<bool(ScanState const&)> const& isCurrent) const
{
    try {
        auto const path = pathOf(request);
        std::ifstream stream(path, std::ios::binary);
        auto scan = stream ? detail::readRelic(stream, request, isCurrent) : std::nullopt;
        if (scan.has_value())
            markUsed(path);

        return scan;
    } catch (std::exception const&) {
        // Whatever is wrong with a relic, scanning again answers the request.
        return std::nullopt;
    }
}

FileScans
Store::loadFiles(ScanKey const& key) const
{
    // The same file can have another hash in every relic.
    std::unordered_map<std::string_view, std::uint64_t> wanted;
    for (auto const& [file, hash] : std::views::zip(key.request.files, key.state.files))
        wanted.emplace(file, hash);

    auto const matches = [&](detail::RelicHeader const& header) {
        auto const& [request, state] = header.key;
        auto const canHelp = state.build == key.state.build
            && request.workingDirectory == key.request.workingDirectory
            && request.markdownRoot == key.request.markdownRoot
            && state.files.size() == header.files.size();
        if (!canHelp)
            return std::vector<std::size_t>{};

        return std::views::iota(0uz, header.files.size())
            | std::views::filter([&](std::size_t index) {
                   auto const found = wanted.find(request.files[index]);
                   return found != wanted.end() && found->second == state.files[index];
               })
            | std::ranges::to<std::vector>();
    };

    FileScans best;
    fs::path source;
    try {
        std::ifstream bestStream;
        std::optional<detail::RelicHeader> bestHeader;
        std::vector<std::size_t> bestMatches;
        for (auto const& entry : relicsByLastUse(directory_)) {
            std::ifstream stream(entry.path(), std::ios::binary);
            auto header = stream ? readHeaderOf(stream) : std::nullopt;
            if (!header.has_value())
                continue;

            auto found = matches(*header);
            if (found.size() <= bestMatches.size())
                continue;

            bestStream = std::move(stream);
            bestHeader = std::move(header);
            bestMatches = std::move(found);
            source = entry.path();
        }

        if (bestHeader.has_value())
            best = detail::readFileScans(bestStream, *bestHeader, bestMatches);
    } catch (std::exception const&) {
        // Whatever is wrong with a relic, scanning gives the results.
        return {};
    }

    if (!best.empty())
        markUsed(source);

    return best;
}

bool
Store::has(ScanKey const& key) const
{
    try {
        std::ifstream stream(pathOf(key.request), std::ios::binary);
        auto const header = stream ? detail::readHeader(stream) : std::nullopt;

        return header.has_value() && header->key == key;
    } catch (std::exception const&) {
        return false;
    }
}

std::expected<void, std::string>
Store::save(
    ScanKey const& key,
    Context const& context,
    std::vector<std::string> const& warnings,
    std::vector<std::string> files,
    Limits const& limits
) const
{
    try {
        auto const path = pathOf(key.request);
        auto written = util::writeFileContents(
            util::OutputFile{path}, detail::encodeRelic(key, context, warnings, std::move(files))
        );
        if (written.has_value())
            dropExcess(path, limits);

        return written;
    } catch (std::exception const& error) {
        return std::unexpected(error.what());
    }
}

std::vector<std::uint64_t>
Store::loadMarks() const
{
    auto const content = util::readFileContents(directory_ / kMarksName);
    if (!content.has_value() || !content->starts_with(kMarksMagic))
        return {};

    try {
        detail::Reader reader(std::string_view(*content).substr(kMarksMagic.size()));
        auto const expected = reader.make<std::uint64_t>();
        auto const marks = reader.make<std::vector<std::uint64_t>>();

        return reader.isFinished() && checksumOf(marks) == expected ? marks : std::vector<std::uint64_t>{};
    } catch (std::exception const&) {
        // Without marks, more is done again than necessary, and nothing is missed.
        return {};
    }
}

std::expected<void, std::string>
Store::saveMarks(std::vector<std::uint64_t> marks) const
{
    auto const isKnown = [known = std::unordered_set(std::from_range, marks)](std::uint64_t mark) {
        return known.contains(mark);
    };
    marks.append_range(loadMarks() | std::views::filter(std::not_fn(isKnown)));
    marks.resize(std::min(marks.size(), kMaxMarks));

    detail::Writer writer;
    writer.write(checksumOf(marks));
    writer.write(marks);

    return util::writeFileContents(
        util::OutputFile{directory_ / kMarksName}, std::vector{std::string(kMarksMagic), writer.take()}
    );
}

std::vector<Summary>
Store::list() const
{
    auto const summarize = [](fs::directory_entry const& entry) {
        std::error_code error;
        auto const size = entry.file_size(error);
        Summary summary{.bytes = error ? 0 : size};
        try {
            std::ifstream stream(entry.path(), std::ios::binary);
            summary.key =
                detail::readHeader(stream).transform([](detail::RelicHeader header) { return std::move(header.key); });
        } catch (std::exception const&) {
            summary.key.reset();
        }

        return summary;
    };

    return relicsByLastUse(directory_) | std::views::transform(summarize) | std::ranges::to<std::vector>();
}

std::expected<Purged, std::string>
Store::purge() const
{
    Purged purged;
    std::error_code error;
    for (auto const& entry : entriesIn(directory_)) {
        if (!isRelic(entry) && !isMarks(entry) && !isIncomplete(entry))
            continue;

        auto const size = entry.file_size(error);
        auto const bytes = error ? 0 : size;

        // Another process may have removed the file already.
        auto const removed = fs::remove(entry.path(), error);
        if (error)
            return std::unexpected(std::format(kRemoveError, entry.path().string(), error.message()));

        if (removed && isRelic(entry)) {
            ++purged.count;
            purged.bytes += bytes;
        }
    }

    // This fails when something else is stored there, which then stays.
    fs::remove(directory_, error);

    return purged;
}

fs::path
Store::pathOf(ScanRequest const& request) const
{
    // The relic holds the whole request, so two requests that share a name only replace each other.
    detail::Writer writer;
    writer.write(request);

    return directory_ / std::format("{:016x}{}", util::checksum(writer.take()), kExtension);
}

void
Store::dropExcess(fs::path const& saved, Limits const& limits) const
{
    std::error_code error;
    auto count = 1uz;
    auto bytes = fs::file_size(saved, error);
    auto const isOther = [&](fs::directory_entry const& entry) { return entry.path().filename() != saved.filename(); };
    for (auto const& relic : relicsByLastUse(directory_) | std::views::filter(isOther)) {
        auto const size = relic.file_size(error);
        if (error)
            continue;

        if (count < limits.count && bytes + size <= limits.bytes) {
            ++count;
            bytes += size;
        } else {
            fs::remove(relic.path(), error);
        }
    }

    // A process that was killed while saving leaves its file behind; a recent one may still be in use.
    auto const abandoned = fs::file_time_type::clock::now() - kAbandonedAfter;
    for (auto const& entry : entriesIn(directory_) | std::views::filter(isIncomplete)) {
        auto const written = entry.last_write_time(error);
        if (!error && written < abandoned)
            fs::remove(entry.path(), error);
    }
}

}  // namespace vibe::relic
