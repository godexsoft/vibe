#pragma once

#include "util/ranges.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <ranges>
#include <string_view>

namespace vibe::util {

/**
 * @brief A 64-bit hash that is the same in every process and build of Vibe, for telling contents apart.
 *
 * Takes eight bytes at a time, because it runs over every file of a project. A change within eight aligned bytes always
 * gives another hash. It does not protect against contents that are made to collide.
 *
 * @param bytes The bytes to hash
 * @return The hash
 */
inline std::uint64_t
checksum(std::string_view bytes)
{
    static constexpr std::uint64_t kMultiplier = 0x9E3779B97F4A7C15ULL;
    static constexpr auto kHalf = 32;
    static constexpr auto kWordSize = sizeof(std::uint64_t);

    // Both steps can be undone, so different words never lead to the same hash.
    auto const mix = [](std::uint64_t hash, std::uint64_t word) {
        hash = (hash ^ word) * kMultiplier;
        return hash ^ (hash >> kHalf);
    };
    auto const wordAt = [&](std::size_t offset) {
        std::uint64_t word{};
        auto const part = bytes.substr(offset, kWordSize);
        std::memcpy(&word, part.data(), part.size());

        return word;
    };

    // The size, mixed in first, tells the padding of the last word from zeros in the content.
    auto const wholeWords = bytes.size() / kWordSize;
    auto const hash = std::views::iota(0uz, wholeWords)
        | std::views::transform([&](std::size_t index) { return wordAt(index * kWordSize); })
        | ranges::fold(mix(kMultiplier, bytes.size()), mix);

    return mix(hash, wordAt(wholeWords * kWordSize));
}

}  // namespace vibe::util
