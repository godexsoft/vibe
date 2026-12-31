#include "relic/scan_key.hpp"
#include "temp_directory.hpp"

#include <gtest/gtest.h>

#include <optional>

namespace {

using vibe::relic::buildIdentity;
using vibe::testing::TempDirectory;

TEST(ScanKeyTest, IdentifiesReleasesByVersionAndDevelopmentBuildsByContent)
{
    TempDirectory const fixture{"vibe_scan_key"};
    auto const first = fixture.createFile("first", "code");
    auto const copy = fixture.createFile("copy", "code");
    auto const other = fixture.createFile("other", "edit");

    EXPECT_TRUE(buildIdentity("1.2.3", first).has_value());
    EXPECT_EQ(buildIdentity("1.2.3", first), buildIdentity("1.2.3", other));
    EXPECT_EQ(buildIdentity("1.2.3", first), buildIdentity("1.2.3", std::nullopt));
    EXPECT_NE(buildIdentity("1.2.3", first), buildIdentity("1.2.4", first));

    EXPECT_TRUE(buildIdentity("dev-1", first).has_value());
    EXPECT_EQ(buildIdentity("dev-1", first), buildIdentity("dev-1", copy));
    EXPECT_NE(buildIdentity("dev-1", first), buildIdentity("dev-1", other));
    EXPECT_NE(buildIdentity("dev-1", first), buildIdentity("dev-2", first));
    EXPECT_EQ(buildIdentity("dev-1", std::nullopt), std::nullopt);
    EXPECT_EQ(buildIdentity("dev-1", fixture.root() / "missing"), std::nullopt);
}

}  // namespace
