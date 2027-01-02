#include "core/execution.hpp"
#include "core/types.hpp"
#include "relic/scan_key.hpp"
#include "relic/store.hpp"
#include "relic_files.hpp"
#include "scoped_environment.hpp"
#include "temp_directory.hpp"
#include "util/file_io.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <iterator>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace fs = std::filesystem;
namespace relic = vibe::relic;

using namespace std::chrono_literals;
using vibe::testing::contextNamed;
using vibe::testing::relicFiles;
using vibe::testing::ScopedEnvironment;
using vibe::testing::storeIn;
using vibe::testing::TempDirectory;

relic::ScanKey
keyOf(std::string const& file, std::uint64_t hash = 1)
{
    return {.request = {.files = {file}}, .state = {.build = "build", .files = {hash}}};
}

TEST(RelicStoreTest, KeepsOneRelicForEachRequest)
{
    TempDirectory const fixture{"vibe_relic_key"};
    auto const key = keyOf("a.cpp");
    ASSERT_TRUE(storeIn(fixture.root()).save(key, contextNamed("::a"), {"warning"}).has_value());

    auto const saved = storeIn(fixture.root()).load(key);
    ASSERT_TRUE(saved.has_value());
    EXPECT_EQ(saved->context.functions.front().name, "::a");
    EXPECT_EQ(saved->warnings, std::vector<std::string>{"warning"});

    // A newer state of the same request takes the place of the older one.
    ASSERT_TRUE(storeIn(fixture.root()).save(keyOf("a.cpp", 2), contextNamed("::b"), {}).has_value());
    EXPECT_EQ(relicFiles(fixture.root()).size(), 1);
    EXPECT_FALSE(storeIn(fixture.root()).load(key).has_value());
}

TEST(RelicStoreTest, SurvivesConcurrentWritersReadersAndPurges)
{
    TempDirectory const fixture{"vibe_relic_race"};
    auto const directory = fixture.root() / "cache";
    std::atomic_size_t loaded{};
    std::atomic_size_t wrong{};
    vibe::core::parallelFor(480, [&](std::size_t round) {
        auto const version = round % 5;
        auto const key = keyOf("a.cpp", version);
        if (round % 2 == 0) {
            std::ignore = storeIn(directory).save(key, contextNamed(std::format("::version{}", version)), {});
        } else if (round % 81 == 0) {
            std::ignore = storeIn(directory).purge();
        } else if (auto const saved = storeIn(directory).load(key); saved.has_value()) {
            ++loaded;
            if (saved->context.functions.front().name != std::format("::version{}", version))
                ++wrong;
        }
    });

    EXPECT_GT(loaded, 0);
    EXPECT_EQ(wrong, 0);
    ASSERT_TRUE(storeIn(directory).save(keyOf("a.cpp"), contextNamed("::last"), {}).has_value());
    EXPECT_TRUE(storeIn(directory).load(keyOf("a.cpp")).has_value());
    EXPECT_EQ(std::ranges::distance(fs::directory_iterator(directory), fs::directory_iterator()), 1);
}

TEST(RelicStoreTest, DropsTheLeastRecentlyUsedRelics)
{
    TempDirectory const fixture{"vibe_relic_limits"};
    auto const& directory = fixture.root();

    // Moves every use so far into the past, so that the next one is clearly later.
    auto const age = [&] {
        for (auto const& file : relicFiles(directory))
            fs::last_write_time(file, fs::last_write_time(file) - 1min);
    };
    auto const save = [&](std::string const& file, relic::Limits const& limits) {
        ASSERT_TRUE(storeIn(directory).save(keyOf(file), contextNamed(file), {}, {}, limits).has_value());
        age();
    };
    auto const isKept = [&](std::string const& file) { return storeIn(directory).has(keyOf(file)); };
    save("a", {.count = 3});
    save("b", {.count = 3});
    save("c", {.count = 3});
    ASSERT_TRUE(storeIn(directory).load(keyOf("a")).has_value());
    age();
    save("d", {.count = 3});
    EXPECT_TRUE(isKept("a"));
    EXPECT_FALSE(isKept("b"));
    EXPECT_TRUE(isKept("c"));
    EXPECT_TRUE(isKept("d"));

    auto const size = fs::file_size(relicFiles(directory).front());
    save("e", {.count = 8, .bytes = (2 * size) + (size / 2)});
    EXPECT_EQ(relicFiles(directory).size(), 2);
    EXPECT_TRUE(isKept("d"));
    EXPECT_TRUE(isKept("e"));

    // A relic that is too large on its own still answers the next scan.
    save("f", {.count = 8, .bytes = 1});
    EXPECT_EQ(relicFiles(directory).size(), 1);
    EXPECT_TRUE(isKept("f"));
}

TEST(RelicStoreTest, RemovesFilesOfWritersThatWereKilled)
{
    TempDirectory const fixture{"vibe_relic_abandoned"};
    auto const abandoned = fixture.createFile("a.relic.1-2-3.vibe-tmp", "partial");
    auto const active = fixture.createFile("b.relic.1-2-4.vibe-tmp", "partial");
    ASSERT_TRUE(vibe::util::isTemporaryFile(abandoned));
    fs::last_write_time(abandoned, fs::file_time_type::clock::now() - 2h);
    ASSERT_TRUE(storeIn(fixture.root()).save(keyOf("a"), {}, {}).has_value());
    EXPECT_FALSE(fs::exists(abandoned));
    EXPECT_TRUE(fs::exists(active));
    EXPECT_EQ(relicFiles(fixture.root()).size(), 1);
}

TEST(RelicStoreTest, PurgesOnlyRelics)
{
    TempDirectory const fixture{"vibe_relic_purge"};
    auto const directory = fixture.root() / "project";
    auto const absent = storeIn(directory).purge();
    ASSERT_TRUE(absent.has_value()) << absent.error();
    EXPECT_EQ(absent->count, 0);
    EXPECT_FALSE(fs::exists(directory));

    ASSERT_TRUE(storeIn(directory).save(keyOf("a"), {}, {}).has_value());
    ASSERT_TRUE(storeIn(directory).save(keyOf("b"), {}, {}).has_value());
    ASSERT_TRUE(storeIn(fixture.root() / "other").save(keyOf("a"), {}, {}).has_value());
    fixture.createFile("project/a.relic.1-2-3.vibe-tmp", "partial");
    auto const note = fixture.createFile("project/note.txt", "mine");
    auto const size = fs::file_size(relicFiles(directory).front());

    auto const purged = storeIn(directory).purge();
    ASSERT_TRUE(purged.has_value()) << purged.error();
    EXPECT_EQ(purged->count, 2);
    EXPECT_EQ(purged->bytes, 2 * size);
    EXPECT_TRUE(fs::exists(note));
    EXPECT_EQ(std::ranges::distance(fs::directory_iterator(directory), fs::directory_iterator()), 1);
    EXPECT_EQ(storeIn(fixture.root() / "other").list().size(), 1);

    fs::remove(note);
    ASSERT_TRUE(storeIn(directory).purge().has_value());
    EXPECT_FALSE(fs::exists(directory));
}

TEST(RelicStoreTest, FindsOneDirectoryPerProject)
{
    TempDirectory const fixture{"vibe_relic_location"};
    auto const base = fixture.root() / "base";
    ScopedEnvironment const environment("VIBE_RELIC_DIR", base.string());
    auto const root = fixture.createDir("project");
    auto const store = relic::Store::open(root);
    ASSERT_TRUE(store.has_value()) << store.error();
    EXPECT_EQ(store->root(), fs::canonical(root));
    EXPECT_EQ(store->directory().parent_path(), base);
    EXPECT_FALSE(fs::exists(base));

    fs::create_directory_symlink(root, fixture.root() / "link");
    EXPECT_EQ(relic::Store::open(root / ".")->directory(), store->directory());
    EXPECT_EQ(relic::Store::open(fixture.root() / "link")->directory(), store->directory());
    EXPECT_NE(relic::Store::open(fixture.createDir("other"))->directory(), store->directory());
    EXPECT_FALSE(relic::Store::open(fixture.root() / "missing").has_value());
    EXPECT_FALSE(relic::Store::open(fixture.createFile("file")).has_value());

    EXPECT_TRUE(store->contains(root / "a.cpp"));
    EXPECT_TRUE(store->contains(root / "deep" / ".." / "a.cpp"));
    EXPECT_FALSE(store->contains(root / ".." / "other" / "a.cpp"));
    EXPECT_FALSE(store->contains(fixture.root() / "project-two" / "a.cpp"));
}

TEST(RelicStoreTest, ChoosesTheBaseDirectoryFromTheEnvironment)
{
    TempDirectory const fixture{"vibe_relic_environment"};
    auto const baseOf = [&] { return relic::Store::open(fixture.root())->directory().parent_path(); };
    ScopedEnvironment const home("HOME", "/home/someone");
    ScopedEnvironment const unset("VIBE_RELIC_DIR", std::nullopt);
    {
        ScopedEnvironment const xdg("XDG_CACHE_HOME", "/xdg");
        EXPECT_EQ(baseOf(), "/xdg/vibe/relics");
    }

    ScopedEnvironment const relativeXdg("XDG_CACHE_HOME", "relative");
#ifdef __APPLE__
    EXPECT_EQ(baseOf(), "/home/someone/Library/Caches/vibe/relics");
#else
    EXPECT_EQ(baseOf(), "/home/someone/.cache/vibe/relics");
#endif

    ScopedEnvironment const noHome("HOME", std::nullopt);
    EXPECT_FALSE(relic::Store::open(fixture.root()).has_value());
    ScopedEnvironment const off("VIBE_RELIC_DIR", "");
    auto const disabled = relic::Store::open(fixture.root());
    ASSERT_FALSE(disabled.has_value());
    EXPECT_TRUE(disabled.error().contains("turned off")) << disabled.error();
}

}  // namespace
