#include "util/checksum.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <ranges>
#include <string>
#include <unordered_set>

namespace {

using vibe::util::checksum;

TEST(ChecksumTest, StaysTheSameInEveryBuild)
{
    // Saved relics depend on these values. When they change, raise the version of the relic format.
    EXPECT_EQ(checksum(""), 0x352CD6833D627234U);
    EXPECT_EQ(checksum("Vibe"), 0xF98BB4F25EE6B7C9U);
    EXPECT_EQ(checksum("int answer();\n"), 0xDEDB6BCC896959DEU);
}

TEST(ChecksumTest, DiffersForEveryChangedByteAndSize)
{
    for (auto const size : std::views::iota(0uz, 40uz)) {
        std::string const text(size, 'x');
        std::unordered_set<std::uint64_t> hashes{
            checksum(text), checksum(text + std::string(1, '\0')), checksum(text + std::string(2, '\0'))
        };
        for (auto const at : std::views::iota(0uz, size)) {
            auto changed = text;
            changed[at] = '\0';
            hashes.insert(checksum(changed));
        }

        EXPECT_EQ(hashes.size(), size + 3) << size;
    }
}

}  // namespace
