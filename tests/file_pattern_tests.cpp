#include "core/types.hpp"  // Include SourceFile definition
#include "util/detail/file_pattern.hpp"
#include "util/pattern_string.hpp"

#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <spdlog/common.h>
#include <spdlog/spdlog.h>

#include <algorithm>  // For std::ranges::sort
#include <filesystem>
#include <iterator>
#include <string>
#include <vector>

namespace vibe::testing {

using vibe::SourceFile;

using vibe::util::PatternString;

class MockFSReader {
public:
    using Result = std::expected<std::vector<SourceFile>, std::string>;
    MOCK_METHOD(Result, findFilesRecursively, (std::filesystem::path const&), (const));
};

class FilePatternMockTest : public ::testing::Test {
protected:
    MockFSReader reader_;

    FilePatternMockTest()
    {
        spdlog::set_level(spdlog::level::off);
    }

    static std::vector<std::string>
    getSortedPaths(std::vector<SourceFile> const& files)
    {
        std::vector<std::string> paths;
        std::filesystem::path const currentDir = std::filesystem::current_path();
        std::ranges::transform(files, std::back_inserter(paths), [&currentDir](auto const& sf) {
            try {
                return std::filesystem::relative(sf.value_of(), currentDir).string();
            } catch (std::filesystem::filesystem_error const& e) {
                spdlog::warn("Could not get relative path for {}: {}", sf.value_of().string(), e.what());
                return sf.value_of().string();
            }
        });
        std::ranges::sort(paths);

        return paths;
    }
};

TEST_F(FilePatternMockTest, SingleDirSinglePattern_FindsCppFiles)
{
    std::vector<SourceFile> const mockFiles = {
        SourceFile{"./src/main.cpp"},
        SourceFile{"./src/util.cpp"},
        SourceFile{"./src/core/core.cpp"},
        SourceFile{"./tests/test.cpp"},
        SourceFile{"./include/header.hpp"},
    };

    EXPECT_CALL(reader_, findFilesRecursively(std::filesystem::path("."))).WillOnce(::testing::Return(mockFiles));

    auto result = util::detail::FilePatternBase<MockFSReader>::discover(
        std::filesystem::path("."), PatternString{".*\\.cpp$"}, reader_
    );

    ASSERT_TRUE(result.has_value());

    // Order might vary, check content
    auto const expectedPaths = getSortedPaths({
        SourceFile{"./src/main.cpp"},
        SourceFile{"./src/util.cpp"},
        SourceFile{"./src/core/core.cpp"},
        SourceFile{"./tests/test.cpp"},
    });
    auto const actualPaths = getSortedPaths(result.value());
    EXPECT_EQ(actualPaths, expectedPaths);
}

TEST_F(FilePatternMockTest, SingleDirSinglePattern_FindsHeaderFiles)
{
    std::vector<SourceFile> const mockFiles = {
        SourceFile{"./src/main.cpp"},
        SourceFile{"./include/header.hpp"},
        SourceFile{"./include/utils.h"},
    };

    EXPECT_CALL(reader_, findFilesRecursively(std::filesystem::path("."))).WillOnce(::testing::Return(mockFiles));

    auto result = util::detail::FilePatternBase<MockFSReader>::discover(
        std::filesystem::path("."), PatternString{".*\\.(hpp|h)$"}, reader_
    );

    ASSERT_TRUE(result.has_value());
    auto const expectedPaths = getSortedPaths({SourceFile{"./include/header.hpp"}, SourceFile{"./include/utils.h"}});
    auto const actualPaths = getSortedPaths(result.value());
    EXPECT_EQ(actualPaths, expectedPaths);
}

TEST_F(FilePatternMockTest, SingleDirSinglePattern_FindsFilesInSpecificDirectory)
{
    // Mock reader returns paths relative to the mocked search dir "."
    std::vector<SourceFile> const mockFiles = {
        SourceFile{"./src/main.cpp"},
        SourceFile{"./src/util.cpp"},
        SourceFile{"./src/core/core.cpp"},
        SourceFile{"./tests/test.cpp"},
    };

    EXPECT_CALL(reader_, findFilesRecursively(std::filesystem::path("."))).WillOnce(::testing::Return(mockFiles));

    // The pattern itself restricts the directory
    auto result = util::detail::FilePatternBase<MockFSReader>::discover(
        std::filesystem::path("."), PatternString{".*/src/.*\\.cpp$"}, reader_
    );

    ASSERT_TRUE(result.has_value());
    auto const expectedPaths = getSortedPaths({
        SourceFile{"./src/main.cpp"},
        SourceFile{"./src/util.cpp"},
        SourceFile{"./src/core/core.cpp"},
    });
    auto const actualPaths = getSortedPaths(result.value());
    EXPECT_EQ(actualPaths, expectedPaths);
}

TEST_F(FilePatternMockTest, SingleDirSinglePattern_HandlesNoMatchingFiles)
{
    std::vector<SourceFile> const mockFiles = {
        SourceFile{"./src/main.cpp"},
        SourceFile{"./include/header.hpp"},
    };

    EXPECT_CALL(reader_, findFilesRecursively(std::filesystem::path("."))).WillOnce(::testing::Return(mockFiles));

    auto result = util::detail::FilePatternBase<MockFSReader>::discover(
        std::filesystem::path("."), PatternString{".*\\.java$"}, reader_
    );

    ASSERT_TRUE(result.has_value());
    EXPECT_TRUE(result->empty());
}

TEST_F(FilePatternMockTest, SingleDirSinglePattern_UsesCustomStartDirectory)
{
    std::filesystem::path const customDir = "custom/path";

    EXPECT_CALL(reader_, findFilesRecursively(customDir)).WillOnce(::testing::Return(std::vector<SourceFile>{}));

    auto const result =
        util::detail::FilePatternBase<MockFSReader>::discover(customDir, PatternString{".*\\.cpp$"}, reader_);
    EXPECT_TRUE(result.has_value());
}

TEST_F(FilePatternMockTest, SingleDirSinglePattern_HandlesInvalidRegex)
{
    // No need to set expectations on reader_ as regex error happens first
    auto result = util::detail::FilePatternBase<MockFSReader>::discover(
        std::filesystem::path("."), PatternString{".*[unclosed.regex$"}, reader_
    );

    ASSERT_FALSE(result.has_value());
    EXPECT_TRUE(result.error().contains("Invalid regex pattern"));
}

TEST_F(FilePatternMockTest, MultiDirMultiPattern_FindsCppAndHpp)
{
    std::filesystem::path const dir1 = "project/src";
    std::filesystem::path const dir2 = "project/include";

    std::vector<SourceFile> const mockFilesDir1 = {
        SourceFile{"project/src/main.cpp"},
        SourceFile{"project/src/util.cpp"},
        SourceFile{"project/src/config.txt"},  // Should be ignored by pattern
    };
    std::vector<SourceFile> const mockFilesDir2 = {
        SourceFile{"project/include/header.hpp"},
        SourceFile{"project/include/impl.ipp"},  // Should be ignored by pattern
        SourceFile{"project/include/common.h"},  // Should be matched by second pattern
    };

    EXPECT_CALL(reader_, findFilesRecursively(dir1)).WillOnce(::testing::Return(mockFilesDir1));
    EXPECT_CALL(reader_, findFilesRecursively(dir2)).WillOnce(::testing::Return(mockFilesDir2));

    std::vector<std::filesystem::path> const searchDirs = {dir1, dir2};
    std::vector<PatternString> const searchPatterns = {
        PatternString{".*\\.cpp$"},
        PatternString{".*\\.(hpp|h)$"},
    };

    auto result = util::detail::FilePatternBase<MockFSReader>::discover(searchDirs, searchPatterns, reader_);

    ASSERT_TRUE(result.has_value());

    std::string fileListStr;
    for (auto const& file : result.value()) {
        if (!fileListStr.empty())
            fileListStr += ", ";

        fileListStr += file.value_of().string();
    }

    auto const expectedPaths = getSortedPaths({
        SourceFile{"project/src/main.cpp"},
        SourceFile{"project/src/util.cpp"},
        SourceFile{"project/include/header.hpp"},
        SourceFile{"project/include/common.h"},
    });
    auto actualPaths = getSortedPaths(result.value());

    // We expect 4 files: 2 cpp, 1 hpp, 1 h
    EXPECT_EQ(actualPaths.size(), 4);
    EXPECT_NE(std::ranges::find(actualPaths, "project/src/main.cpp"), actualPaths.end());
    EXPECT_NE(std::ranges::find(actualPaths, "project/src/util.cpp"), actualPaths.end());
    EXPECT_NE(std::ranges::find(actualPaths, "project/include/header.hpp"), actualPaths.end());
    EXPECT_NE(std::ranges::find(actualPaths, "project/include/common.h"), actualPaths.end());
}

TEST_F(FilePatternMockTest, MultiDirMultiPattern_HandlesOverlapAndUniqueness)
{
    std::filesystem::path const dir1 = "src";
    std::filesystem::path const dir2 = "src/subdir";  // Subdirectory also searched

    std::vector<SourceFile> const mockFilesDir1 = {
        SourceFile{"src/a.cpp"},
        SourceFile{"src/b.hpp"},
        // Does not explicitly list subdir files, relies on recursive nature
    };
    std::vector<SourceFile> const mockFilesDir2 = {
        SourceFile{"src/subdir/c.cpp"},
        SourceFile{"src/subdir/d.hpp"},
    };

    // Mock the recursive find from BOTH start points.
    // The discover function iterates dirs, calling findFilesRecursively for each.
    // The mock should return what recursive search *from that point* would find.
    EXPECT_CALL(reader_, findFilesRecursively(dir1))
        .WillOnce(
            ::testing::Return(
                std::vector<SourceFile>{
                    SourceFile{"src/a.cpp"},
                    SourceFile{"src/b.hpp"},
                    SourceFile{"src/subdir/c.cpp"},  // Found recursively from dir1
                    SourceFile{"src/subdir/d.hpp"},  // Found recursively from dir1
                }
            )
        );
    EXPECT_CALL(reader_, findFilesRecursively(dir2))
        .WillOnce(
            ::testing::Return(
                std::vector<SourceFile>{
                    SourceFile{"src/subdir/c.cpp"},  // Found directly from dir2
                    SourceFile{"src/subdir/d.hpp"},  // Found directly from dir2
                }
            )
        );

    std::vector<std::filesystem::path> const searchDirs = {dir1, dir2};
    std::vector<PatternString> const searchPatterns = {
        PatternString{".*\\.cpp$"},
        PatternString{".*\\.hpp$"},
    };

    auto result = util::detail::FilePatternBase<MockFSReader>::discover(searchDirs, searchPatterns, reader_);

    ASSERT_TRUE(result.has_value());

    // Even though c.cpp and d.hpp are found twice by the mocks, the result should be unique
    EXPECT_EQ(result.value().size(), 4);
    auto actualPaths = getSortedPaths(result.value());

    EXPECT_NE(std::ranges::find(actualPaths, "src/a.cpp"), actualPaths.end());
    EXPECT_NE(std::ranges::find(actualPaths, "src/b.hpp"), actualPaths.end());
    EXPECT_NE(std::ranges::find(actualPaths, "src/subdir/c.cpp"), actualPaths.end());
    EXPECT_NE(std::ranges::find(actualPaths, "src/subdir/d.hpp"), actualPaths.end());
}

TEST_F(FilePatternMockTest, MultiDirMultiPattern_HandlesEmptyInputs)
{
    std::vector<std::filesystem::path> const noDirs = {};
    std::vector<PatternString> const noPatterns = {};
    std::vector<std::filesystem::path> const oneDir = {"."};
    std::vector<PatternString> const onePattern = {PatternString{".*"}};

    auto result1 = util::detail::FilePatternBase<MockFSReader>::discover(noDirs, onePattern, reader_);
    ASSERT_FALSE(result1.has_value());
    EXPECT_NE(result1.error().find("No start directories"), std::string::npos);

    auto result2 = util::detail::FilePatternBase<MockFSReader>::discover(oneDir, noPatterns, reader_);
    ASSERT_FALSE(result2.has_value());
    EXPECT_NE(result2.error().find("No patterns"), std::string::npos);
}

TEST_F(FilePatternMockTest, MultiDirMultiPattern_HandlesReaderError)
{
    std::filesystem::path const dir1 = "dir1";
    std::filesystem::path const dir2 = "dir2";  // This one returns an error

    EXPECT_CALL(reader_, findFilesRecursively(dir1))
        .WillOnce(::testing::Return(std::vector<SourceFile>{SourceFile{"dir1/a.cpp"}}));
    EXPECT_CALL(reader_, findFilesRecursively(dir2))
        .WillOnce(::testing::Return(std::unexpected(std::string("Permission denied"))));

    std::vector<std::filesystem::path> const searchDirs = {dir1, dir2};
    std::vector<PatternString> const searchPatterns = {PatternString{".*\\.cpp$"}};

    auto result = util::detail::FilePatternBase<MockFSReader>::discover(searchDirs, searchPatterns, reader_);

    // Expecting an error because one directory failed
    ASSERT_FALSE(result.has_value());
    EXPECT_NE(result.error().find("Directory 'dir2'"), std::string::npos);
    EXPECT_NE(result.error().find("Permission denied"), std::string::npos);
}

}  // namespace vibe::testing
