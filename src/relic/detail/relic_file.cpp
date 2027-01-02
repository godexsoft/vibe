#include "relic/detail/relic_file.hpp"

#include "core/execution.hpp"
#include "core/types.hpp"
#include "relic/detail/context_codec.hpp"
#include "relic/detail/reader.hpp"
#include "relic/detail/relic_header.hpp"
#include "relic/detail/writer.hpp"
#include "relic/file_scan.hpp"
#include "relic/saved_scan.hpp"
#include "relic/scan_key.hpp"
#include "util/checksum.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <ios>
#include <istream>
#include <numeric>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vibe::relic::detail {
namespace {

// Change the last digit when the encoding changes in a way that the build identity does not tell.
constexpr std::string_view kMagic = "VIBERLC3";

constexpr auto kPrefixSize = kMagic.size() + (2 * sizeof(std::uint64_t));

std::string
readBytes(std::istream& stream, std::uint64_t size)
{
    std::string bytes(size, '\0');
    stream.read(bytes.data(), static_cast<std::streamsize>(size));

    return bytes;
}

}  // namespace

std::vector<std::string>
encodeRelic(
    ScanKey const& key,
    Context const& context,
    std::vector<std::string> const& warnings,
    std::vector<std::string> files,
    std::size_t partCount
)
{
    auto parts = encodeParts(context, partCount);
    auto const describe = [](std::vector<std::string> const& contents) {
        std::vector<RelicPart> described(contents.size());
        core::parallelFor(contents.size(), [&](std::size_t index) {
            described[index] = {.size = contents[index].size(), .checksum = util::checksum(contents[index])};
        });

        return described;
    };
    RelicHeader const header{.key = key, .warnings = warnings, .parts = describe(parts), .files = describe(files)};

    Writer headerWriter;
    headerWriter.write(header);
    auto headerBytes = headerWriter.take();

    Writer prefixWriter;
    prefixWriter.write(static_cast<std::uint64_t>(headerBytes.size()));
    prefixWriter.write(util::checksum(headerBytes));

    std::vector<std::string> content{std::string(kMagic) + prefixWriter.take(), std::move(headerBytes)};
    content.append_range(parts | std::views::as_rvalue);
    content.append_range(files | std::views::as_rvalue);

    return content;
}

std::optional<RelicHeader>
readHeader(std::istream& stream)
{
    // The open file keeps its content even when another process replaces the relic meanwhile.
    stream.seekg(0, std::ios::end);
    auto const end = stream.tellg();
    stream.seekg(0);
    if (!stream || end < static_cast<std::streamoff>(kPrefixSize))
        return std::nullopt;

    auto remaining = static_cast<std::uint64_t>(end) - kPrefixSize;
    auto const prefix = readBytes(stream, kPrefixSize);
    if (!stream || !prefix.starts_with(kMagic))
        return std::nullopt;

    Reader prefixReader(std::string_view(prefix).substr(kMagic.size()));
    auto const size = prefixReader.make<std::uint64_t>();
    auto const expected = prefixReader.make<std::uint64_t>();
    if (size > remaining)
        return std::nullopt;

    auto const bytes = readBytes(stream, size);
    if (!stream || util::checksum(bytes) != expected)
        return std::nullopt;

    Reader reader(bytes);
    auto header = reader.make<RelicHeader>();
    remaining -= size;
    for (auto const* parts : {&header.parts, &header.files}) {
        for (auto const& part : *parts) {
            if (part.size > remaining)
                return std::nullopt;

            remaining -= part.size;
        }
    }

    if (!header.files.empty() && header.files.size() != header.key.request.files.size())
        return std::nullopt;

    return reader.isFinished() && remaining == 0 ? std::optional(std::move(header)) : std::nullopt;
}

std::optional<SavedScan>
readRelic(std::istream& stream, ScanRequest const& request, std::function<bool(ScanState const&)> const& isCurrent)
{
    auto header = readHeader(stream);
    if (!header.has_value() || header->key.request != request || !isCurrent(header->key.state))
        return std::nullopt;

    auto parts = header->parts
        | std::views::transform([&](RelicPart const& part) { return readBytes(stream, part.size); })
        | std::ranges::to<std::vector>();
    if (!stream)
        return std::nullopt;

    auto const isIntact = core::isTrueForAll(parts.size(), [&](std::size_t index) {
        return util::checksum(parts[index]) == header->parts[index].checksum;
    });
    if (!isIntact)
        return std::nullopt;

    auto context = decodeParts(std::move(parts));
    if (!context.has_value())
        return std::nullopt;

    return SavedScan{.context = std::move(*context), .warnings = std::move(header->warnings)};
}

FileScans
readFileScans(std::istream& stream, RelicHeader const& header, std::vector<std::size_t> const& indexes)
{
    auto const sizes = header.files | std::views::transform(&RelicPart::size);
    stream.clear();
    stream.seekg(0, std::ios::end);
    auto const start =
        static_cast<std::uint64_t>(stream.tellg()) - std::ranges::fold_left(sizes, std::uint64_t{}, std::plus{});

    // The scans end the file, one after another in the order of the header.
    std::vector<std::uint64_t> offsets(header.files.size());
    std::exclusive_scan(sizes.begin(), sizes.end(), offsets.begin(), start);

    std::vector<std::string> contents(indexes.size());
    std::ranges::transform(indexes, contents.begin(), [&](std::size_t index) {
        stream.seekg(static_cast<std::streamoff>(offsets[index]));
        return readBytes(stream, sizes[index]);
    });

    if (!stream)
        return {};

    std::vector<std::optional<FileScan>> scans(indexes.size());
    core::parallelFor(indexes.size(), [&](std::size_t at) {
        if (util::checksum(contents[at]) == header.files[indexes[at]].checksum)
            scans[at] = decodeFileScan(contents[at]);

        std::string().swap(contents[at]);
    });

    FileScans found;
    for (auto&& [index, scan] : std::views::zip(indexes, scans)) {
        if (scan.has_value())
            found.try_emplace(header.key.request.files[index], std::move(*scan));
    }

    return found;
}

}  // namespace vibe::relic::detail
