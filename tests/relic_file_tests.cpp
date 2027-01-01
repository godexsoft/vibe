#include "core/types.hpp"
#include "relic/detail/relic_file.hpp"
#include "relic/saved_scan.hpp"
#include "relic/scan_key.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <optional>
#include <ranges>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace relic = vibe::relic;

relic::ScanKey
keyWith(std::uint64_t size)
{
    return {
        .request = {.workingDirectory = "/project", .files = {"a.cpp"}},
        .state = {.build = "build", .files = {{.size = size}}},
    };
}

std::string
relicOf(relic::ScanKey const& key, std::string const& name)
{
    vibe::Context context;
    context.functions.push_back({.name = name});

    return relic::detail::encodeRelic(key, context, {"warning"}) | std::views::join | std::ranges::to<std::string>();
}

std::optional<relic::SavedScan>
read(std::string const& bytes, relic::ScanKey const& key)
{
    std::istringstream stream(bytes);
    try {
        return relic::detail::readRelic(stream, key);
    } catch (std::exception const&) {
        return std::nullopt;
    }
}

TEST(RelicFileTest, RestoresWhatWasSaved)
{
    auto const key = keyWith(1);
    auto const saved = read(relicOf(key, "::a"), key);
    ASSERT_TRUE(saved.has_value());
    EXPECT_EQ(saved->context.functions.front().name, "::a");
    EXPECT_EQ(saved->warnings, std::vector<std::string>{"warning"});

    std::istringstream stream(relicOf(key, "::a"));
    auto const header = relic::detail::readHeader(stream);
    ASSERT_TRUE(header.has_value());
    EXPECT_EQ(header->key, key);
}

TEST(RelicFileTest, BelongsToExactlyOneKey)
{
    auto const key = keyWith(1);
    auto const bytes = relicOf(key, "::a");
    auto const isFound = [&](std::function<void(relic::ScanKey&)> const& change) {
        auto other = key;
        change(other);

        return read(bytes, other).has_value();
    };
    EXPECT_TRUE(isFound([](auto&) {}));
    EXPECT_FALSE(isFound([](auto& other) { other.state.build = "other"; }));
    EXPECT_FALSE(isFound([](auto& other) { ++other.state.files[0].size; }));
    EXPECT_FALSE(isFound([](auto& other) { ++other.state.files[0].modifiedNanoseconds; }));
    EXPECT_FALSE(isFound([](auto& other) { ++other.state.files[0].changedNanoseconds; }));
    EXPECT_FALSE(isFound([](auto& other) { ++other.state.files[0].inode; }));
    EXPECT_FALSE(isFound([](auto& other) { other.request.workingDirectory = "/"; }));
    EXPECT_FALSE(isFound([](auto& other) { other.request.markdownRoot = "/"; }));
    EXPECT_FALSE(isFound([](auto& other) { other.request.distributeGroupDocs = true; }));
    EXPECT_FALSE(isFound([](auto& other) { other.request.resolveDocumentation = true; }));
    EXPECT_FALSE(isFound([](auto& other) { other.request.files = {"a", "cpp"}; }));
}

TEST(RelicFileTest, RejectsDamageAnywhere)
{
    auto const key = keyWith(1);
    auto const bytes = relicOf(key, "::a");
    for (auto const at : std::views::iota(0uz, bytes.size())) {
        auto damaged = bytes;
        damaged[at] = static_cast<char>(damaged[at] ^ 0x10);
        EXPECT_FALSE(read(damaged, key).has_value()) << "byte " << at;
        EXPECT_FALSE(read(bytes.substr(0, at), key).has_value()) << "size " << at;
    }

    EXPECT_FALSE(read(bytes + "x", key).has_value());
}

TEST(RelicFileTest, RejectsAMixOfTwoRelics)
{
    auto const first = relicOf(keyWith(1), "::aaaa");
    auto const second = relicOf(keyWith(2), "::bbbb");
    ASSERT_EQ(first.size(), second.size());
    auto accepted = 0;
    for (auto const at : std::views::iota(0uz, first.size() + 1)) {
        auto const mix = first.substr(0, at) + second.substr(at);
        for (auto const& [size, name] : {std::pair(1, "::aaaa"), std::pair(2, "::bbbb")}) {
            if (auto const saved = read(mix, keyWith(static_cast<std::uint64_t>(size))); saved.has_value()) {
                ++accepted;
                EXPECT_EQ(saved->context.functions.front().name, name) << at;
            }
        }
    }

    EXPECT_GT(accepted, 0);
}

}  // namespace
