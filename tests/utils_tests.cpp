#include "core/execution.hpp"
#include "temp_directory.hpp"
#include "util/file_io.hpp"
#include "util/markdown.hpp"
#include "util/monadic_pipe.hpp"
#include "util/sharded_cache.hpp"
#include "util/util.hpp"

#include <fn/and_then.hpp>
#include <fn/or_else.hpp>
#include <fn/transform.hpp>
#include <fn/transform_error.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

namespace {

TEST(ShardedCacheTest, KeepsTheFirstValueOfAKey)
{
    vibe::util::ShardedCache<int> cache;
    EXPECT_EQ(cache.find("key"), nullptr);
    auto const& first = cache.insert("key", 1);
    EXPECT_EQ(&cache.insert("key", 2), &first);
    EXPECT_EQ(cache.find("key"), &first);
    EXPECT_EQ(first, 1);

    cache.clear();
    EXPECT_EQ(cache.find("key"), nullptr);
}

TEST(ShardedCacheTest, GivesEveryThreadTheSameEntry)
{
    static constexpr auto kKeys = 100uz;
    static constexpr auto kTasks = 10'000uz;

    vibe::util::ShardedCache<std::size_t> cache;
    std::vector<std::size_t const*> entries(kTasks);
    vibe::core::parallelFor(kTasks, [&](std::size_t task) {
        auto const key = std::to_string(task % kKeys);
        auto const* found = cache.find(key);
        entries[task] = found == nullptr ? &cache.insert(key, task) : found;
    });

    EXPECT_TRUE(std::ranges::all_of(std::views::iota(0uz, kTasks), [&](std::size_t task) {
        auto const* entry = entries[task];
        return entry == cache.find(std::to_string(task % kKeys)) && *entry % kKeys == task % kKeys;
    }));
}

TEST(MarkdownTest, RendersPipeTableWithInlineMarkupAndResolvedLinks)
{
    auto const html = vibe::util::renderMarkdownToHtml(
        vibe::util::MarkdownText{"| Feature | Example |\n| :--- | ---: |\n| **Links** | [Counter](counter.md) |\n"},
        vibe::util::HeadingPrefix{""},
        vibe::util::LinkResolver{[](std::string_view target) { return target == "counter.md" ? "counter.html" : ""; }},
        vibe::util::ImageResolver{[](std::string_view) { return ""; }}
    );
    EXPECT_NE(html.find("<table>"), std::string::npos);
    EXPECT_NE(html.find("<th>Feature</th>"), std::string::npos);
    EXPECT_NE(html.find("<strong>Links</strong>"), std::string::npos);
    EXPECT_NE(html.find("href=\"counter.html\""), std::string::npos);
    EXPECT_EQ(html.find("| :--- |"), std::string::npos);
}

TEST(MarkdownTest, KeepsTextImmediatelyFollowingPipeTable)
{
    auto const html = vibe::util::renderMarkdownToHtml(
        vibe::util::MarkdownText{"| Name | Value |\n| --- | --- |\n| A | 1 |\nFollowing text.\n"},
        vibe::util::HeadingPrefix{""},
        vibe::util::LinkResolver{[](std::string_view) { return ""; }},
        vibe::util::ImageResolver{[](std::string_view) { return ""; }}
    );
    EXPECT_NE(html.find("<td>A</td>"), std::string::npos);
    EXPECT_NE(html.find("<p>Following text.</p>"), std::string::npos);
}

TEST(MarkdownTest, RendersPipeTableInsideListItem)
{
    auto const html = vibe::util::renderMarkdownToHtml(
        vibe::util::MarkdownText{
            "- **Details**\n\n"
            "  | Name | Value |\n"
            "  | --- | --- |\n"
            "  | [A](a.md) | **one** |\n\n"
            "  More details.\n"
        },
        vibe::util::HeadingPrefix{""},
        vibe::util::LinkResolver{[](std::string_view target) { return target == "a.md" ? "a.html" : ""; }},
        vibe::util::ImageResolver{[](std::string_view) { return ""; }}
    );
    auto const listStart = html.find("<li>");
    auto const table = html.find("<table>");
    auto const listEnd = html.find("</li>");
    ASSERT_NE(listStart, std::string::npos);
    ASSERT_NE(table, std::string::npos);
    ASSERT_NE(listEnd, std::string::npos);
    EXPECT_LT(listStart, table);
    EXPECT_LT(table, listEnd);
    EXPECT_NE(html.find("<th>Name</th>"), std::string::npos);
    EXPECT_NE(html.find("href=\"a.html\""), std::string::npos);
    EXPECT_NE(html.find("<strong>one</strong>"), std::string::npos);
    EXPECT_NE(html.find("<p>More details.</p>"), std::string::npos);
    EXPECT_EQ(html.find("| --- |"), std::string::npos);
}

TEST(MarkdownTest, RendersKnownEmojiShortcodesOnlyInText)
{
    auto const source =
        "# Status :white_check_mark:\n\nDone :heavy_check_mark: and :warning:. "
        "Unknown :not_an_emoji:. `:white_check_mark:` "
        "[link :warning:](path/:warning:)\n\n```text\n:white_check_mark:\n```\n";
    auto const contents = vibe::util::inspectMarkdown(source);
    ASSERT_TRUE(contents.title);
    EXPECT_EQ(contents.title->text, "Status ✅");
    auto const html = vibe::util::renderMarkdownToHtml(
        vibe::util::MarkdownText{source},
        vibe::util::HeadingPrefix{""},
        vibe::util::LinkResolver{[](std::string_view) { return ""; }},
        vibe::util::ImageResolver{[](std::string_view) { return ""; }}
    );
    EXPECT_NE(html.find("Done ✔️ and ⚠️."), std::string::npos);
    EXPECT_NE(html.find("Unknown :not_an_emoji:."), std::string::npos);
    EXPECT_NE(html.find("<code>:white_check_mark:</code>"), std::string::npos);
    EXPECT_NE(html.find("href=\"path/:warning:\""), std::string::npos);
    EXPECT_NE(html.find(":white_check_mark:\n</code></pre>"), std::string::npos);
}

TEST(MarkdownTest, RendersTaskListsWithoutChangingOrdinaryBrackets)
{
    auto const html = vibe::util::renderMarkdownToHtml(
        vibe::util::MarkdownText{"- [ ] Open\n- [x] Done **now**\n- [X] Also done\n- [maybe] Plain\n\n"
                                 "1. [ ] Parent\n   - [x] Child\n\n`[x]`\n"},
        vibe::util::HeadingPrefix{""},
        vibe::util::LinkResolver{[](std::string_view) { return ""; }},
        vibe::util::ImageResolver{[](std::string_view) { return ""; }}
    );
    EXPECT_NE(html.find("<input type=\"checkbox\" disabled> Open"), std::string::npos);
    EXPECT_NE(html.find("<input type=\"checkbox\" checked disabled> Done <strong>now</strong>"), std::string::npos);
    EXPECT_NE(html.find("<input type=\"checkbox\" checked disabled> Also done"), std::string::npos);
    EXPECT_NE(html.find("[maybe] Plain"), std::string::npos);
    EXPECT_NE(html.find("<input type=\"checkbox\" disabled> Parent"), std::string::npos);
    EXPECT_NE(html.find("<input type=\"checkbox\" checked disabled> Child"), std::string::npos);
    EXPECT_NE(html.find("<code>[x]</code>"), std::string::npos);
}

std::string
renderPlain(std::string_view source, std::string_view headingPrefix = "")
{
    return vibe::util::renderMarkdownToHtml(
        vibe::util::MarkdownText{source},
        vibe::util::HeadingPrefix{headingPrefix},
        vibe::util::LinkResolver{[](std::string_view) { return ""; }},
        vibe::util::ImageResolver{[](std::string_view) { return ""; }}
    );
}

TEST(MarkdownTest, RendersTaskMarkerFollowedOnlyByInlineMarkup)
{
    EXPECT_EQ(
        renderPlain("- [x] **bold**\n- [x]tight\n"),
        "<ul>\n<li><input type=\"checkbox\" checked disabled> <strong>bold</strong></li>\n<li>[x]tight</li>\n</ul>\n"
    );
}

TEST(MarkdownTest, RendersPipeTableRowsExactly)
{
    EXPECT_EQ(
        renderPlain("| a | b | c |\n| --- | --- | --- |\n| 1 | 2 | 3 |\n| 4 | 5 | 6 |\n"),
        "<table>\n<thead><tr>\n<th>a</th><th>b</th><th>c</th>\n</tr></thead>\n<tbody>\n"
        "<tr>\n<td>1</td><td>2</td><td>3</td>\n</tr>\n"
        "<tr>\n<td>4</td><td>5</td><td>6</td>\n</tr>\n</tbody></table>\n"
    );
}

TEST(MarkdownTest, RendersPipeTableWithoutBody)
{
    auto const headerOnly = "<table>\n<thead><tr>\n<th>a</th><th>b</th>\n</tr></thead>\n<tbody>\n</tbody></table>\n";
    EXPECT_EQ(renderPlain("| a | b |\n| --- | --- |\n"), headerOnly);
    EXPECT_EQ(renderPlain("| a | b |\n| --- | --- |\n| 1 |\n"), std::string(headerOnly) + "<p>| 1 |</p>\n");
}

TEST(MarkdownTest, RendersPipeTableWithoutOuterPipesOrWithSurroundingSpaces)
{
    auto const expected =
        "<table>\n<thead><tr>\n<th>a</th><th>b</th>\n</tr></thead>\n<tbody>\n"
        "<tr>\n<td>1</td><td>2</td>\n</tr>\n</tbody></table>\n";
    EXPECT_EQ(renderPlain("a | b\n--- | ---\n1 | 2\n"), expected);
    EXPECT_EQ(renderPlain("  | a | b |   \n| --- | --- |\t\n| 1 | 2 | \n"), expected);
}

TEST(MarkdownTest, SlugsHeadingsFromLettersDigitsAndSeparators)
{
    EXPECT_EQ(renderPlain("# AZ az\t09-_.:!\n", "p-"), "<h3><span id=\"p-az-az-09-_\"></span>AZ az\t09-_.:!</h3>\n");
    EXPECT_EQ(renderPlain("# !?\n", "p-"), "<h3><span id=\"p-section\"></span>!?</h3>\n");
}

TEST(MarkdownTest, NumbersRepeatedHeadingIds)
{
    EXPECT_EQ(
        renderPlain("# Same\n## Same\n### Same\n", "p-"),
        "<h3><span id=\"p-same\"></span>Same</h3>\n"
        "<h4><span id=\"p-same-1\"></span>Same</h4>\n"
        "<h5><span id=\"p-same-2\"></span>Same</h5>\n"
    );
}

TEST(MarkdownTest, TakesExplicitHeadingIdsOnlyAfterWhitespace)
{
    EXPECT_EQ(renderPlain("# Title {#Custom}\n", "p-"), "<h3><span id=\"p-custom\"></span>Title</h3>\n");
    EXPECT_EQ(renderPlain("# Title\t{#tabbed}\n", "p-"), "<h3><span id=\"p-tabbed\"></span>Title</h3>\n");
    EXPECT_EQ(renderPlain("# {#only}\n", "p-"), "<h3><span id=\"p-only\"></span></h3>\n");
    EXPECT_EQ(renderPlain("# Title{#glued}\n", "p-"), "<h3><span id=\"p-titleglued\"></span>Title{#glued}</h3>\n");
}

TEST(MarkdownTest, StripsClosingHashesBeforeExplicitHeadingId)
{
    auto const closed = vibe::util::inspectMarkdown("# Title # {#closed}\n");
    ASSERT_TRUE(closed.title);
    EXPECT_EQ(closed.title->text, "Title");

    auto const hashInWord = vibe::util::inspectMarkdown("# C# {#csharp}\n");
    ASSERT_TRUE(hashInWord.title);
    EXPECT_EQ(hashInWord.title->text, "C#");
}

TEST(MarkdownTest, LowercasesOnlyAsciiLettersInFragments)
{
    EXPECT_EQ(vibe::util::normalizeMarkdownFragment("AZaz09@[-_"), "azaz09@[-_");
}

TEST(MonadicPipeTest, OptionalPipeUsesArgumentDependentLookup)
{
    std::optional<int> const input = 3;
    auto increment = [](int value) { return value + 1; };
    auto doubleValue = [](int value) -> std::optional<int> { return value * 2; };
    auto fallback = [] -> std::optional<int> { return -1; };

    EXPECT_EQ(input | fn::transform(increment) | fn::and_then(doubleValue), 8);
    EXPECT_EQ(std::optional<int>{} | fn::or_else(fallback), -1);
}

TEST(MonadicPipeTest, ExpectedPipePreservesMoveOnlyValuesAndErrors)
{
    using Result = std::expected<std::unique_ptr<int>, std::string>;
    auto takeValue = [](std::unique_ptr<int> value) -> std::expected<int, std::string> { return *value; };
    auto prefixError = [](std::string const& error) { return "Error: " + error; };

    auto success = Result{std::make_unique<int>(42)} | fn::and_then(takeValue);
    ASSERT_TRUE(success.has_value());
    EXPECT_EQ(*success, 42);

    auto failure =
        Result{std::unexpected(std::string{"failed"})} | fn::and_then(takeValue) | fn::transform_error(prefixError);
    ASSERT_FALSE(failure.has_value());
    EXPECT_EQ(failure.error(), "Error: failed");
}

}  // namespace

namespace vibe::testing {

class TempFileStructure {
public:
    TempFileStructure()
        : root_(temp_.root())
    {
        std::filesystem::create_directory(root_ / "src");
        std::filesystem::create_directory(root_ / "include");
        std::filesystem::create_directory(root_ / "src/core");
        std::filesystem::create_directory(root_ / "tests");

        createFile(root_ / "src/main.cpp", "int main() { return 0; }");
        createFile(root_ / "src/util.cpp", "// Utility functions");
        createFile(root_ / "src/core/core.cpp", "// Core functionality");
        createFile(root_ / "include/header.hpp", "// Header file");
        createFile(root_ / "include/utils.h", "// C header");
        createFile(root_ / "tests/test.cpp", "// Test file");
        createFile(root_ / "README.md", "# Test Project");
        createFile(root_ / ".gitignore", "build/");
    }

    [[nodiscard]] std::filesystem::path
    root() const
    {
        return root_;
    }

private:
    TempDirectory temp_{"test_files_tmp"};
    std::filesystem::path root_;

    static void
    createFile(std::filesystem::path const& path, std::string const& content)
    {
        std::ofstream file(path);
        file << content;
    }
};

/**
 * @brief Test suite for util.hpp readFile function
 */
class ReadFileTest : public ::testing::Test {
protected:
    void
    SetUp() override
    {
        testFilePath_ = temp_.root() / "test_read_file.txt";
        std::ofstream file(testFilePath_);
        file << "Line 1\nLine 2\nLine 3\n";
        file.close();
    }

    TempDirectory temp_{"vibe_read_file_test"};
    std::filesystem::path testFilePath_;
};

TEST_F(ReadFileTest, ReadsFileCorrectly)
{
    std::string const content = util::readFileContents(testFilePath_).value();
    EXPECT_EQ(content, "Line 1\nLine 2\nLine 3\n");
}

TEST_F(ReadFileTest, ThrowsExceptionForNonExistentFile)
{
    std::string const nonExistentFile = "does_not_exist.txt";
    auto result = util::readFileContents(nonExistentFile);
    ASSERT_FALSE(result);
    EXPECT_NE(result.error().find("Failed to open file"), std::string::npos);
}

TEST(WriteFileTest, ReplacesExistingFileWithoutLeavingTemporaryFiles)
{
    TempDirectory const temp{"vibe_write_file_test"};
    auto const directory = temp.root();
    auto const path = directory / "nested" / "page.html";

    ASSERT_TRUE(util::writeFileContents(util::OutputFile{path}, util::FileContents{std::string(100'000, 'a')}));
    ASSERT_TRUE(util::writeFileContents(util::OutputFile{path}, util::FileContents{"short"}));

    EXPECT_EQ(util::readFileContents(path).value(), "short");
    EXPECT_EQ(std::distance(std::filesystem::directory_iterator(path.parent_path()), {}), 1);
}

TEST(WriteFileTest, KeepsConcurrentWritersOfOneFileApart)
{
    TempDirectory const temp{"vibe_write_file_race_test"};
    auto const path = temp.root() / "page.html";
    auto const contents = std::views::iota(0uz, 64uz)
        | std::views::transform([](std::size_t index) { return std::string(100'000 + index, 'a'); })
        | std::ranges::to<std::vector>();

    std::vector<std::string> errors(contents.size());
    vibe::core::parallelFor(contents.size(), [&](std::size_t index) {
        auto const written = util::writeFileContents(util::OutputFile{path}, util::FileContents{contents[index]});
        if (!written.has_value())
            errors[index] = written.error();
    });

    EXPECT_EQ(errors, std::vector<std::string>(contents.size()));
    EXPECT_TRUE(std::ranges::contains(contents, util::readFileContents(path).value()));
    EXPECT_EQ(std::distance(std::filesystem::directory_iterator(temp.root()), {}), 1);
}

TEST(WriteFileTest, RefusesTargetThatIsADirectory)
{
    TempDirectory const temp{"vibe_write_file_dir_test"};
    auto const directory = temp.root();
    std::filesystem::create_directories(directory / "taken" / "child");

    auto const result = util::writeFileContents(util::OutputFile{directory / "taken"}, util::FileContents{"content"});

    ASSERT_FALSE(result);
    EXPECT_NE(result.error().find("Failed to open file for writing"), std::string::npos);
    EXPECT_FALSE(std::filesystem::exists(directory / "taken.vibe-tmp"));
}

/**
 * @brief Test suite for util.hpp splitNamespace function
 */
class SplitNamespaceTest : public ::testing::Test {};

TEST_F(SplitNamespaceTest, SplitsCorrectly)
{
    auto parts = util::splitNamespace("std::vector::iterator");
    ASSERT_EQ(parts.size(), 3);
    EXPECT_EQ(parts[0], "std");
    EXPECT_EQ(parts[1], "vector");
    EXPECT_EQ(parts[2], "iterator");
}

TEST_F(SplitNamespaceTest, HandlesEmptyNamespace)
{
    auto const parts = util::splitNamespace("");
    EXPECT_TRUE(parts.empty());
}

TEST_F(SplitNamespaceTest, HandlesSingleNamespace)
{
    auto parts = util::splitNamespace("std");
    ASSERT_EQ(parts.size(), 1);
    EXPECT_EQ(parts[0], "std");
}

/**
 * @brief Test suite for util.hpp normalizeContent function
 */
class NormalizeContentTest : public ::testing::Test {};

TEST_F(NormalizeContentTest, RemovesAsterisksFromComments)
{
    std::string const input =
        " * This is a comment\n"
        " *   with indentation kept\n"
        "no decoration here";

    std::string const expected =
        "This is a comment\n"
        "  with indentation kept\n"
        "no decoration here";

    EXPECT_EQ(util::normalizeContent(input), expected);
}

TEST_F(NormalizeContentTest, HandlesEmptyContent)
{
    EXPECT_EQ(util::normalizeContent(""), "");
}

TEST_F(NormalizeContentTest, HandlesContentWithoutAsterisks)
{
    std::string const input = "Line 1\nLine 2\nLine 3";
    EXPECT_EQ(util::normalizeContent(input), input);
}

}  // namespace vibe::testing
