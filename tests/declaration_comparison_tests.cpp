#include "context/declaration_comparison.hpp"
#include "core/types.hpp"
#include "parse/source_processing.hpp"
#include "rich_context.hpp"

#include <gtest/gtest.h>

#include <array>
#include <string>
#include <string_view>

namespace {

using vibe::hasSameDeclarations;

vibe::Context
contextOf(std::string_view source)
{
    return vibe::parse::extractContext(vibe::SourceText{std::string(source)}, "file.cpp").value();
}

TEST(DeclarationComparisonTest, IgnoresLocationsCommentsAndBodies)
{
    auto const source = std::string(vibe::testing::kRichSource);
    EXPECT_TRUE(hasSameDeclarations(contextOf(source), contextOf(source)));
    EXPECT_TRUE(hasSameDeclarations(contextOf(source), contextOf("\n// Hi.\n\n" + source)));
    EXPECT_TRUE(hasSameDeclarations(
        contextOf("int two();\nint one() { return 1; }\n"),
        contextOf("int two();\nint one()\n{\n    if (two())\n        return two();\n\n    return 2;\n}\n")
    ));
}

TEST(DeclarationComparisonTest, NoticesEveryOtherDifference)
{
    static constexpr auto kSources = std::to_array<std::string_view>({
        "int one(int a);\n",
        "long one(int a);\n",
        "int one(long a);\n",
        "/** @brief One. */\nint one(int a);\n",
        "/** @brief One. @param a First. */\nint one(int a);\n",
        "/** @brief One. @param a Second. */\nint one(int a);\n",
        "/** @brief One. @param b First. */\nint one(int a);\n",
        "struct Lid {};\n",
        "struct Lid { int size; };\n",
        "struct Lid : Dot {};\n",
        "using Way = int;\n",
        "using Way = long;\n",
        "enum class Way { Up };\n",
        "enum class Way { Up, Down };\n",
    });

    for (auto const& left : kSources) {
        for (auto const& right : kSources)
            EXPECT_EQ(hasSameDeclarations(contextOf(left), contextOf(right)), &left == &right) << left << right;
    }
}

TEST(DeclarationComparisonTest, ComparesWhatPointersPointTo)
{
    auto const contextWith = [](auto value) {
        vibe::Context context;
        context.functions.push_back({.doc = vibe::Document{.brief = value}});

        return context;
    };
    EXPECT_TRUE(hasSameDeclarations(contextWith("a"), contextWith("a")));
    EXPECT_FALSE(hasSameDeclarations(contextWith("a"), contextWith("b")));
}

}  // namespace
