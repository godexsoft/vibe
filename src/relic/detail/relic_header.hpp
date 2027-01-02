#pragma once

#include "relic/scan_key.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace vibe::relic::detail {

/**
 * @brief Describes one encoded part of the context that follows the header.
 */
struct RelicPart {
    /**
     * @brief The number of bytes.
     */
    std::uint64_t size{};

    /**
     * @brief The checksum of the bytes.
     */
    std::uint64_t checksum{};
};

/**
 * @brief Everything in a relic besides the context.
 *
 * One checksum covers the header, and the header holds the checksum of every part. So bytes of different relics
 * never pass as one.
 */
struct RelicHeader {
    /**
     * @brief Identifies the scan.
     */
    ScanKey key;

    /**
     * @brief The warnings the scan gave, in file order.
     */
    std::vector<std::string> warnings;

    /**
     * @brief The parts of the context, in order.
     */
    std::vector<RelicPart> parts;

    /**
     * @brief The results of the single files, which follow the context, in the order of the request; none if they were
     * not saved.
     */
    std::vector<RelicPart> files;
};

}  // namespace vibe::relic::detail
