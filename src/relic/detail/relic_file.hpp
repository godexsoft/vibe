#pragma once

#include "core/types.hpp"
#include "relic/detail/relic_header.hpp"
#include "relic/saved_scan.hpp"
#include "relic/scan_key.hpp"

#include <cstddef>
#include <functional>
#include <istream>
#include <optional>
#include <string>
#include <vector>

namespace vibe::relic::detail {

/**
 * @brief How many parts a context is split into.
 */
inline constexpr auto kPartCount = 64uz;

/**
 * @brief Makes the content of a relic file.
 *
 * A file starts with a format mark, the size of the header, and its checksum. The header and the parts of the context
 * follow.
 *
 * @param key Identifies the scan
 * @param context The merged context
 * @param warnings The warnings the scan gave, in file order
 * @param partCount How many parts to split the context into, which are read in parallel
 * @return The pieces to write one after another
 */
std::vector<std::string>
encodeRelic(
    ScanKey const& key,
    Context const& context,
    std::vector<std::string> const& warnings,
    std::size_t partCount = kPartCount
);

/**
 * @brief Reads the header of a relic file, and checks that the file has the size it tells.
 *
 * May throw when the content is damaged in a way that the checksum does not reveal.
 *
 * @param stream The open file; afterwards at the first part of the context
 * @return The header, or nothing when the file is damaged or has another format
 */
std::optional<RelicHeader>
readHeader(std::istream& stream);

/**
 * @brief Reads a whole relic file.
 *
 * May throw when the content is damaged in a way that the checksums do not reveal.
 *
 * @param stream The open file
 * @param request What the scan is asked for
 * @param isCurrent Whether the answer still holds, given the state it was saved in; asked before the context is read
 * @return The result, or nothing when the file is damaged, answers another request, or is not current
 */
std::optional<SavedScan>
readRelic(std::istream& stream, ScanRequest const& request, std::function<bool(ScanState const&)> const& isCurrent);

}  // namespace vibe::relic::detail
