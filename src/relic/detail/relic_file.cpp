#include "relic/detail/relic_file.hpp"

#include "core/execution.hpp"
#include "core/types.hpp"
#include "relic/detail/context_codec.hpp"
#include "relic/detail/reader.hpp"
#include "relic/detail/relic_header.hpp"
#include "relic/detail/writer.hpp"
#include "relic/saved_scan.hpp"
#include "relic/scan_key.hpp"
#include "util/checksum.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <ios>
#include <istream>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vibe::relic::detail {
namespace {

// Change the last digit when the encoding changes in a way that the build identity does not tell.
constexpr std::string_view kMagic = "VIBERLC2";

constexpr auto kPartCount = 64uz;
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
encodeRelic(ScanKey const& key, Context const& context, std::vector<std::string> const& warnings)
{
    auto parts = encodeParts(context, kPartCount);
    RelicHeader header{.key = key, .warnings = warnings, .parts = std::vector<RelicPart>(parts.size())};
    core::parallelFor(parts.size(), [&](std::size_t index) {
        header.parts[index] = {.size = parts[index].size(), .checksum = util::checksum(parts[index])};
    });

    Writer headerWriter;
    headerWriter.write(header);
    auto headerBytes = headerWriter.take();

    Writer prefixWriter;
    prefixWriter.write(static_cast<std::uint64_t>(headerBytes.size()));
    prefixWriter.write(util::checksum(headerBytes));

    std::vector<std::string> content{std::string(kMagic) + prefixWriter.take(), std::move(headerBytes)};
    content.append_range(parts | std::views::as_rvalue);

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
    for (auto const& part : header.parts) {
        if (part.size > remaining)
            return std::nullopt;

        remaining -= part.size;
    }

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

}  // namespace vibe::relic::detail
