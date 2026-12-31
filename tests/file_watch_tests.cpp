#include "core/types.hpp"
#include "live/file_watch.hpp"
#include "temp_directory.hpp"
#include "util/pattern_string.hpp"
#include "wait.hpp"
#include "watch_directory.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;

using namespace std::chrono_literals;
using vibe::live::FileWatch;
using vibe::testing::TempDirectory;
using vibe::testing::watchCpp;

// Longer than the steps in which file systems advance their clocks.
void
letFilesSettle()
{
    vibe::testing::waitFor(150ms);
}

TEST(FileWatchTest, ReportsEachChangeOnce)
{
    TempDirectory const directory("vibe_file_watch_test");
    auto const edited = directory.createFile("a/edited.cpp", "int a;\n");
    auto const removed = directory.createFile("removed.hpp", "int b;\n");
    directory.createFile("same.hpp", "int c;\n");
    letFilesSettle();
    auto watch = watchCpp(directory.root());
    EXPECT_TRUE(watch.check().empty());

    directory.createFile("a/edited.cpp", "int d;\n");
    fs::remove(removed);
    auto const added = directory.createFile("b/added.cpp", "int e;\n");
    directory.createFile("notes.txt", "Not C++.\n");
    letFilesSettle();
    EXPECT_EQ(watch.check(), (std::vector<fs::path>{edited, added, removed}));
    EXPECT_TRUE(watch.check().empty());

    fs::rename(added, edited);
    letFilesSettle();
    EXPECT_EQ(watch.check(), (std::vector<fs::path>{edited, added}));
}

TEST(FileWatchTest, LeavesAFileThatJustChangedForTheNextLook)
{
    TempDirectory const directory("vibe_file_watch_test");
    auto const file = directory.createFile("file.hpp", "int a;\n");
    letFilesSettle();
    auto watch = watchCpp(directory.root());

    directory.createFile("file.hpp", "int a; int");
    auto const early = watch.check();
    EXPECT_TRUE(watch.hasPending());
    letFilesSettle();
    auto const late = watch.check();
    EXPECT_FALSE(watch.hasPending());
    EXPECT_TRUE(early.empty());
    EXPECT_EQ(late, std::vector<fs::path>{file});
}

TEST(FileWatchTest, ReportsAnEditAtTheMomentItStarts)
{
    TempDirectory const directory("vibe_file_watch_test");
    auto const file = directory.createFile("file.hpp", "int a;\n");
    auto watch = watchCpp(directory.root());
    directory.createFile("file.hpp", "int b;\n");
    letFilesSettle();
    EXPECT_EQ(watch.check(), std::vector<fs::path>{file});
    EXPECT_TRUE(watch.check().empty());
}

TEST(FileWatchTest, SurvivesADirectoryThatDisappears)
{
    TempDirectory const directory("vibe_file_watch_test");
    auto const file = directory.createFile("src/file.hpp", "int a;\n");
    letFilesSettle();
    auto watch = watchCpp(directory.root() / "src");
    fs::remove_all(directory.root() / "src");
    EXPECT_EQ(watch.check(), std::vector<fs::path>{file});
    directory.createFile("src/file.hpp", "int a;\n");
    letFilesSettle();
    EXPECT_EQ(watch.check(), std::vector<fs::path>{file});
}

TEST(FileWatchTest, ReportsWhyItCannotStart)
{
    TempDirectory const directory("vibe_file_watch_test");
    auto const start = [](fs::path const& path, std::string const& pattern) {
        return FileWatch::start({vibe::DirectoryPath{path}}, {vibe::util::PatternString{pattern}});
    };
    EXPECT_FALSE(start(directory.root() / "missing", ".*").has_value());
    EXPECT_FALSE(start(directory.root(), "(").has_value());
    EXPECT_FALSE(FileWatch::start({}, {}).has_value());
}

}  // namespace
