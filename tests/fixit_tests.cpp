#include "lua/fixit.hpp"
#include "temp_directory.hpp"
#include "util/file_io.hpp"

#include <gtest/gtest.h>
#include <sol/error.hpp>
#include <sol/state.hpp>

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>

namespace vibe::testing {
namespace {

class FixitTest : public ::testing::Test {
public:
    void
    add(std::size_t start,
        std::size_t end,
        std::string const& text,
        std::optional<std::string> const& expected = std::nullopt)
    {
        auto edit = lua_.create_table_with("file", file_.string(), "startByte", start, "endByte", end, "text", text);
        if (expected.has_value())
            edit["expected"] = *expected;

        auto edits = lua_.create_table_with(1, edit);
        session_.add(lua_.create_table_with("title", "test edit", "edits", edits));
    }

    [[nodiscard]] std::string
    content() const
    {
        return *util::readFileContents(file_);
    }

protected:
    TempDirectory const temporary_{"fixit_mutation_test"};
    std::filesystem::path const file_ = temporary_.createFile("sample.cpp", "abcdef");
    sol::state lua_;
    lua::FixitSession session_;
};

TEST_F(FixitTest, RejectsInvalidAndStaleRanges)
{
    EXPECT_THROW(add(4, 2, "X"), sol::error);
    EXPECT_THROW(add(0, 7, "X"), sol::error);
    EXPECT_THROW(add(1, 3, "X", "wrong"), sol::error);
    EXPECT_TRUE(session_.fixes().empty());
    EXPECT_EQ(content(), "abcdef");
}

TEST_F(FixitTest, AcceptsAnEditEndingAtTheFileBoundary)
{
    add(0, 6, "replaced");

    ASSERT_TRUE(session_.finish("apply").has_value());
    EXPECT_EQ(content(), "replaced");
}

TEST_F(FixitTest, AppliesOnlyTheSelectedFix)
{
    add(0, 0, "A");
    add(2, 2, "B");

    EXPECT_FALSE(session_.applySelected({0}).has_value());
    EXPECT_FALSE(session_.applySelected({3}).has_value());
    ASSERT_TRUE(session_.applySelected({2}).has_value());
    EXPECT_EQ(content(), "abBcdef");
}

TEST_F(FixitTest, RejectsOverlappingEditsWithoutChangingTheFile)
{
    add(0, 3, "X");
    add(2, 5, "Y");

    auto const result = session_.finish("apply");
    ASSERT_FALSE(result.has_value());
    EXPECT_NE(result.error().find("conflicting fix-its"), std::string::npos);
    EXPECT_EQ(content(), "abcdef");
}

TEST_F(FixitTest, AppliesAdjacentEditsAndDeduplicatesIdenticalEdits)
{
    add(0, 2, "AB");
    add(2, 4, "CD");
    add(2, 4, "CD");

    ASSERT_TRUE(session_.finish("apply").has_value());
    EXPECT_EQ(content(), "ABCDef");
}

TEST_F(FixitTest, RefusesToApplyAfterTheSourceChanges)
{
    add(1, 3, "XY", "bc");
    temporary_.createFile("sample.cpp", "changed");

    auto const result = session_.finish("apply");
    ASSERT_FALSE(result.has_value());
    EXPECT_NE(result.error().find("source changed"), std::string::npos);
    EXPECT_EQ(content(), "changed");
}

TEST_F(FixitTest, PreviewEscapesLineBreaksAndShowsOnlyTheReplacedRange)
{
    temporary_.createFile("sample.cpp", "a\n\rbcd");
    add(1, 4, "X\nY");

    ::testing::internal::CaptureStdout();
    auto const result = session_.finish("preview");
    auto const preview = ::testing::internal::GetCapturedStdout();

    ASSERT_TRUE(result.has_value());
    EXPECT_NE(preview.find("\"\\n\\rb\" -> \"X\\nY\""), std::string::npos);
    EXPECT_EQ(content(), "a\n\rbcd");
}

}  // namespace
}  // namespace vibe::testing
