#include "core/types.hpp"
#include "parse/source_processing.hpp"
#include "relic/detail/context_codec.hpp"
#include "rich_context.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <ranges>
#include <set>
#include <string>

namespace {

using vibe::relic::detail::decodeParts;
using vibe::relic::detail::encodeParts;
using vibe::testing::jsonOf;
using vibe::testing::kRichSource;

TEST(RelicCodecTest, RoundTripsAContextInAnyNumberOfParts)
{
    auto const context = vibe::parse::extractContext(vibe::SourceText{kRichSource}, "rich.cpp").value();
    ASSERT_FALSE(context.classes.empty());
    ASSERT_FALSE(context.enums.empty());
    ASSERT_FALSE(context.namedTypes.empty());
    for (auto const count : {1uz, 3uz, 64uz, 1000uz}) {
        auto const parts = encodeParts(context, count);
        ASSERT_EQ(parts.size(), count);
        auto const decoded = decodeParts(parts);
        ASSERT_TRUE(decoded.has_value()) << decoded.error();
        EXPECT_EQ(jsonOf(*decoded), jsonOf(context));

        // Encoding visits every field, and maps in their iteration order, which spells can observe.
        EXPECT_EQ(encodeParts(*decoded, count), parts);
    }
}

TEST(RelicCodecTest, RoundTripsModules)
{
    static constexpr auto kSource = "export module api.net;\nexport import :client;\nimport <vector>;\n";

    auto const context = vibe::parse::extractContext(vibe::SourceText{kSource}, "net.cpp").value();
    ASSERT_EQ(context.modules.size(), 1);
    ASSERT_EQ(context.modules.front().imports.size(), 2);
    auto const decoded = decodeParts(encodeParts(context, 1));
    ASSERT_TRUE(decoded.has_value()) << decoded.error();
    EXPECT_EQ(jsonOf(*decoded), jsonOf(context));
}

TEST(RelicCodecTest, KeepsTheIterationOrderOfMaps)
{
    vibe::Context context;
    for (auto const index : std::views::iota(0, 5000))
        context.namedTypes[std::format("::type{}", index)] = {.file = "a.hpp"};

    // Many entries share a bucket with the default number of buckets, and few do with a higher one.
    for (auto const buckets : {0uz, 20'000uz}) {
        context.namedTypes.rehash(buckets);
        auto const decoded = decodeParts(encodeParts(context, 8));
        ASSERT_TRUE(decoded.has_value()) << decoded.error();
        EXPECT_TRUE(std::ranges::equal(context.namedTypes | std::views::keys, decoded->namedTypes | std::views::keys));
    }
}

TEST(RelicCodecTest, RejectsDamagedBytes)
{
    vibe::Context context;
    context.functions.push_back({.name = "::run"});
    auto const part = encodeParts(context, 1).front();
    EXPECT_TRUE(decodeParts({part}).has_value());
    EXPECT_FALSE(decodeParts({}).has_value());
    EXPECT_FALSE(decodeParts({"short"}).has_value());
    EXPECT_FALSE(decodeParts({part + "x"}).has_value());
    EXPECT_FALSE(decodeParts({part.substr(0, part.size() - 1)}).has_value());
}

TEST(RelicCodecTest, RejectsImpossibleValues)
{
    vibe::Context context;
    context.functions.push_back({.name = "::run"});
    context.namedTypes["::Box"] = {.file = "a.hpp"};
    auto const part = encodeParts(context, 1).front();
    auto const messageAt = [&](std::size_t offset) {
        auto damaged = part;
        damaged.replace(offset, sizeof(std::uint64_t), sizeof(std::uint64_t), '\xff');
        auto const decoded = decodeParts({damaged});

        return decoded.has_value() ? std::string{} : decoded.error();
    };
    auto const messages = std::views::iota(0uz, part.size() - sizeof(std::uint64_t))
        | std::views::transform(messageAt)
        | std::ranges::to<std::set>();
    for (auto const* const expected : {"flag", "string length", "collection length"})
        EXPECT_TRUE(messages.contains(std::format("Invalid relic {}", expected))) << expected;
}

}  // namespace
