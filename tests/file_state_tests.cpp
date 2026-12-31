#include "temp_directory.hpp"
#include "util/file_state.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>

namespace {

namespace fs = std::filesystem;

using namespace std::chrono_literals;
using vibe::testing::TempDirectory;
using vibe::util::FileState;
using vibe::util::fileState;
using vibe::util::isRecent;

TEST(FileStateTest, ReadsTheStateOfRegularFiles)
{
    TempDirectory const fixture{"vibe_file_state"};
    auto const file = fixture.createFile("a.cpp", "12345");
    auto const state = fileState(file);
    ASSERT_TRUE(state.has_value());
    EXPECT_EQ(state->size, 5);
    fs::create_symlink(file, fixture.root() / "link");
    EXPECT_EQ(fileState(fixture.root() / "link"), state);
    EXPECT_FALSE(fileState(fixture.root()).has_value());
    EXPECT_FALSE(fileState(fixture.root() / "missing").has_value());

    auto const at = [](std::chrono::nanoseconds time) {
        return std::chrono::system_clock::time_point(
            std::chrono::duration_cast<std::chrono::system_clock::duration>(time)
        );
    };
    FileState const fine{.changedNanoseconds = std::chrono::nanoseconds(1000s + 1ms).count()};
    EXPECT_TRUE(isRecent(fine, at(1000s + 50ms)));
    EXPECT_FALSE(isRecent(fine, at(1000s + 200ms)));
    FileState const coarse{.changedNanoseconds = std::chrono::nanoseconds(1000s).count()};
    EXPECT_TRUE(isRecent(coarse, at(1001s)));
    EXPECT_FALSE(isRecent(coarse, at(1003s)));

    // A file time from the future, as after a clock correction, does not count as recent.
    EXPECT_FALSE(isRecent(fine, at(900s)));
}

}  // namespace
