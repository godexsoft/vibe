#pragma once

#include "util/ranges.hpp"

#include <cstdint>
#include <string_view>

namespace vibe::relic::detail {

/**
 * @brief A 64-bit FNV-1a hash, which is the same in every process and build of Vibe.
 *
 * @param bytes The bytes to hash
 * @return The hash
 */
inline std::uint64_t
checksum(std::string_view bytes)
{
    static constexpr std::uint64_t kOffset = 14695981039346656037ULL;
    static constexpr std::uint64_t kPrime = 1099511628211ULL;

    return bytes | util::ranges::fold(kOffset, [](std::uint64_t hash, char byte) {
               return (hash ^ static_cast<std::uint8_t>(byte)) * kPrime;
           });
}

}  // namespace vibe::relic::detail
