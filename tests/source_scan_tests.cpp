#include "core/types.hpp"
#include "parse/source_scan.hpp"
#include "temp_directory.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <ranges>
#include <vector>

namespace {

namespace fs = std::filesystem;

using vibe::parse::SourceScan;
using vibe::testing::TempDirectory;

std::vector<vibe::SourceFile>
filesOf(std::vector<fs::path> const& paths)
{
    return paths
        | std::views::transform([](fs::path const& path) { return vibe::SourceFile{path}; })
        | std::ranges::to<std::vector>();
}

TEST(SourceScanTest, ReadsOnlyNewAndTouchedFiles)
{
    TempDirectory const directory("vibe_source_scan_test");
    auto const first = directory.createFile("first.hpp", "struct First {};\n");
    auto const second = directory.createFile("second.hpp", "struct Second {};\n");
    SourceScan scan({});
    auto const initial = scan.update(filesOf({first, second}), {});
    ASSERT_TRUE(initial.has_value() && initial->has_value());
    EXPECT_EQ((*initial)->changed, (std::vector<fs::path>{first, second}));
    EXPECT_TRUE(scan.hasText(first, "struct First {};\n"));
    EXPECT_FALSE(scan.hasText(first, "struct Second {};\n"));
    EXPECT_FALSE(scan.hasText(directory.root() / "third.hpp", ""));

    directory.createFile("first.hpp", "struct Changed {};\n");
    directory.createFile("second.hpp", "struct Changed {};\n");
    auto const unaware = scan.update(filesOf({first, second}), {});
    ASSERT_TRUE(unaware.has_value());
    EXPECT_FALSE(unaware->has_value());

    auto const aware = scan.update(filesOf({first, second}), {second});
    ASSERT_TRUE(aware.has_value() && aware->has_value());
    EXPECT_EQ((*aware)->changed, std::vector<fs::path>{second});

    auto const fewer = scan.update(filesOf({second}), {});
    ASSERT_TRUE(fewer.has_value() && fewer->has_value());
    EXPECT_TRUE((*fewer)->changed.empty());
    EXPECT_EQ((*fewer)->sources.context.structs.size(), 1);
}

}  // namespace
