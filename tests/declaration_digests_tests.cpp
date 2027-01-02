#include "context/declaration_digests.hpp"
#include "context/detail/declaration_text.hpp"
#include "core/types.hpp"
#include "parse/source_processing.hpp"
#include "rich_context.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace {

using vibe::DeclarationDigests;
using vibe::detail::lookupName;
using vibe::detail::wordsIn;

DeclarationDigests
digestsOf(std::string_view source)
{
    return DeclarationDigests(vibe::parse::extractContext(vibe::SourceText{std::string(source)}, "file.hpp").value());
}

// Whether code can behave differently after the declarations changed.
bool
isAffected(std::string_view code, std::string_view before, std::string_view after)
{
    return digestsOf(before).of(code) != digestsOf(after).of(code);
}

TEST(DeclarationDigestsTest, FindsTheNameThatCodeUses)
{
    EXPECT_EQ(lookupName("::ns::size"), "size");
    EXPECT_EQ(lookupName("::ns::Box<ns::A, int>"), "Box");
    EXPECT_EQ(lookupName("::ns::Box<ns::Pair<A, B>>::size"), "size");
    EXPECT_EQ(lookupName("~Box"), "Box");
    EXPECT_EQ(lookupName("::ns::operator*"), "operator*");
    EXPECT_EQ(lookupName("operator->"), "operator->");
    EXPECT_EQ(lookupName("operator[]"), "operator[]");
    EXPECT_EQ(lookupName("::ns::operator<"), "operator<");
    EXPECT_EQ(lookupName("operator bool"), "operatorbool");
    EXPECT_EQ(lookupName("::ns::operators"), "operators");
    EXPECT_EQ(lookupName("::ns::my_operator"), "my_operator");
    EXPECT_EQ(lookupName(""), "");
    EXPECT_TRUE(
        std::ranges::equal(
            wordsIn("a_1 = 0x1F + b2(\"c d\"); // e"), std::vector<std::string_view>{"a_1", "b2", "c", "d", "e"}
        )
    );
    EXPECT_TRUE(wordsIn("").empty());
}

TEST(DeclarationDigestsTest, FollowsNamesFromTheCode)
{
    static constexpr auto kBefore = "using Size = int;\nSize count();\nstruct Lid {};\n";
    static constexpr auto kAfter = "using Size = long;\nSize count();\nstruct Lid {};\n";

    EXPECT_TRUE(isAffected("Size a;", kBefore, kAfter));
    EXPECT_TRUE(isAffected("auto a = count();", kBefore, kAfter)) << "through the return type";
    EXPECT_FALSE(isAffected("Lid lid;", kBefore, kAfter));
    EXPECT_FALSE(isAffected("int a = other();", kBefore, kAfter));

    EXPECT_TRUE(isAffected("box.size()", "struct Box : A {};", "struct Box : A { int size(); };")) << "a new member";
    EXPECT_FALSE(isAffected("Box box;", "struct Box {};", "struct Box { int size(); };"))
        << "the code has no such name";
    EXPECT_TRUE(isAffected(
        "box.size();",
        "struct Box : A { int size(); }; struct A : B {}; struct B {};",
        "struct Box : A { int size(); }; struct A : B {}; struct B : C {};"
    )) << "through the class and its bases";
    EXPECT_TRUE(isAffected("one();", "void one();", "[[noreturn]] void one();"));
    EXPECT_TRUE(isAffected("ONE(a);", "#define ONE(a) a\n", "#define ONE(a) #a\n"));
}

TEST(DeclarationDigestsTest, FollowsOnlyTypes)
{
    EXPECT_FALSE(isAffected("one();", "int one(int key); int key();", "int one(int key); long key();"));
    EXPECT_TRUE(isAffected("one();", "int one(Key); using Key = int;", "int one(Key); using Key = long;"));
    EXPECT_FALSE(isAffected("one();", "int one(int a = key()); int key();", "int one(int a = key()); long key();"));
    EXPECT_FALSE(isAffected(
        "box.size();",
        "namespace n { struct Box { int size(); }; }",
        "namespace n { struct Box { int size(); }; } namespace m { struct Box {}; }"
    )) << "the class of the member is known by its full name";
}

TEST(DeclarationDigestsTest, IgnoresCallsOfTestMacros)
{
    static constexpr auto kTest = "TEST(Suite, One) { one(); }\n";

    EXPECT_FALSE(isAffected(kTest, kTest, std::string(kTest) + "TEST(Suite, Two) { two(); }\n"));
}

TEST(DeclarationDigestsTest, CountsNamesakesInOtherScopes)
{
    // A lookup by the short name alone is only an answer while there is one such declaration.
    EXPECT_TRUE(isAffected("size();", "int size();", "int size(); namespace other { long size(); }"));
}

TEST(DeclarationDigestsTest, CountsWhatCodeUsesWithoutNamingIt)
{
    static constexpr auto kCode = "auto a = *b; for (auto c : d) e->f = g[0];";

    EXPECT_TRUE(isAffected(kCode, "struct B {};", "struct B { int operator*(); };"));
    EXPECT_TRUE(isAffected(kCode, "struct B {};", "struct B { int* operator->(); };"));
    EXPECT_TRUE(isAffected(kCode, "struct B {};", "struct B { int operator[](int); };"));
    EXPECT_TRUE(isAffected(kCode, "struct B {};", "struct B { int* begin(); };"));
    EXPECT_TRUE(isAffected(kCode, "namespace n {}", "namespace n {}\nusing namespace n;\n"));
    EXPECT_FALSE(isAffected(kCode, "struct B {};", "struct B { bool operator==(B const&) const; };"));
}

TEST(DeclarationDigestsTest, FindsOperatorsThatCodeNames)
{
    static constexpr auto kBefore = "struct B { int operator==(int); operator bool(); };";
    static constexpr auto kAfter = "struct B { long operator==(int); operator bool(); };";

    EXPECT_TRUE(isAffected("b.operator==(1)", kBefore, kAfter));
    EXPECT_TRUE(isAffected("b.operator == (1)", kBefore, kAfter));
    EXPECT_FALSE(isAffected("b.operator<(1)", kBefore, kAfter));
    EXPECT_FALSE(isAffected("b.operator bool()", kBefore, kAfter));
    EXPECT_TRUE(isAffected("b.operator bool()", kBefore, "struct B { int operator==(int); };"));
}

TEST(DeclarationDigestsTest, IgnoresWhatOtherFilesCannotNotice)
{
    auto const source = std::string(vibe::testing::kRichSource);
    EXPECT_FALSE(isAffected(source, source, "\n// Hi.\n\n" + source));
    EXPECT_FALSE(isAffected("one(); two();", "int one();", "/** @brief One. */\nint one();"));
    EXPECT_FALSE(isAffected("one();", "int one() { return 1; }", "int one()\n{\n    return two();\n}\n"));
    EXPECT_FALSE(isAffected("A a;", "struct A {};", "struct A {}; struct B : A {};")) << "a class derives from A";
}

}  // namespace
