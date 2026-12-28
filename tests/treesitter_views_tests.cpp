#include "util/monadic_pipe.hpp"
#include "util/ranges.hpp"
#include "util/treesitter.hpp"
#include "util/treesitter_node.hpp"
#include "util/treesitter_query.hpp"
#include "util/treesitter_views.hpp"

#include <fn/and_then.hpp>
#include <fn/filter.hpp>
#include <fn/transform.hpp>
#include <gtest/gtest.h>

#include <expected>
#include <format>
#include <functional>
#include <optional>
#include <ranges>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace {

namespace views = ts::views;
namespace ranges = vibe::util::ranges;

constexpr std::string_view kSource = R"CPP(
namespace outer {
struct Point {
    int x = 1;
    int y;
};
enum class Mode { Fast, Slow = 2 };
int add(int a, int b) { return a + b; }
}
)CPP";

class TreeSitterViewsTest : public ::testing::Test {
protected:
    ts::Parser parser_;
    ts::Tree tree_ = parser_.parseString(kSource, ts::cppLanguage());
    ts::Node root_ = tree_.rootNode();

    std::vector<std::string>
    types(auto&& nodes) const
    {
        return std::forward<decltype(nodes)>(nodes)
            | std::views::transform([](ts::Node const& node) { return std::string(node.type()); })
            | std::ranges::to<std::vector>();
    }

    std::vector<std::string>
    texts(auto&& nodes) const
    {
        return nodes | std::views::transform(ts::textIn(kSource)) | std::ranges::to<std::vector>();
    }

    [[nodiscard]] ts::Node
    first(std::string_view type) const
    {
        return (views::descendants(root_) | std::views::filter(ts::ofType(type)) | ranges::first).value();
    }
};

static_assert(std::ranges::forward_range<views::ChildrenView>);
static_assert(std::ranges::view<views::ChildrenView>);
static_assert(std::ranges::view<decltype(views::ancestors(ts::Node{}))>);
static_assert(std::ranges::view<decltype(views::descendants(ts::Node{}))>);
static_assert(std::ranges::input_range<views::MatchesView>);
static_assert(std::ranges::view<views::MatchesView>);

TEST_F(TreeSitterViewsTest, ChildrenDistinguishAnonymousAndNamedNodes)
{
    auto const body = first("enumerator_list");
    EXPECT_EQ(texts(views::children(body)), (std::vector<std::string>{"{", "Fast", ",", "Slow = 2", "}"}));
    EXPECT_EQ(texts(views::namedChildren(body)), (std::vector<std::string>{"Fast", "Slow = 2"}));
}

TEST_F(TreeSitterViewsTest, ChildrenOfATemporaryNodeAreSafe)
{
    ASSERT_TRUE(first("namespace_definition").childByFieldName("body").has_value());
    auto const names = views::namedChildren(*first("namespace_definition").childByFieldName("body"))
        | std::views::transform([](ts::Node const& node) { return std::string(node.type()); })
        | std::ranges::to<std::vector>();
    EXPECT_EQ(names, (std::vector<std::string>{"struct_specifier", "enum_specifier", "function_definition"}));
}

TEST_F(TreeSitterViewsTest, ChildrenOfALeafAndOfANullNodeAreEmpty)
{
    EXPECT_TRUE(views::children(first("number_literal")) | ranges::empty);
    EXPECT_TRUE(views::children(ts::Node{}) | ranges::empty);
    EXPECT_TRUE(views::descendants(ts::Node{}) | ranges::empty);
}

TEST_F(TreeSitterViewsTest, FieldChildrenSelectOnlyTheField)
{
    auto const point = first("field_declaration_list");
    EXPECT_EQ(
        texts(
            views::namedChildren(point)
            | std::views::filter(ts::ofType("field_declaration"))
            | std::views::transform([](ts::Node const& field) {
                  return views::fieldChildren(field, "declarator") | ranges::first;
              })
            | ranges::compact
        ),
        (std::vector<std::string>{"x", "y"})
    );
    EXPECT_TRUE(views::fieldChildren(point, "no_such_field") | ranges::empty);
}

TEST_F(TreeSitterViewsTest, ChildIteratorsAreMultiPass)
{
    auto const children = views::namedChildren(first("enumerator_list"));
    auto it = children.begin();
    auto const copy = it;
    ++it;
    EXPECT_EQ((*copy).text(kSource), "Fast");
    EXPECT_EQ((*it).text(kSource), "Slow = 2");
    EXPECT_NE(copy, it);
}

TEST_F(TreeSitterViewsTest, AncestorsClimbToTheRoot)
{
    EXPECT_EQ(
        types(views::ancestors(first("number_literal"))),
        (std::vector<std::string>{
            "field_declaration",
            "field_declaration_list",
            "struct_specifier",
            "declaration_list",
            "namespace_definition",
            "translation_unit"
        })
    );
}

TEST_F(TreeSitterViewsTest, AncestorsMatchRepeatedParentLookups)
{
    auto const check = [](auto const& self, ts::Node const& node) -> void {
        auto const repeated = views::iterate(node.parent(), ts::parentOf) | std::ranges::to<std::vector>();

        EXPECT_EQ(node.ancestors(), repeated) << node.type() << " at " << node.startByte();

        for (auto const& child : views::children(node))
            self(self, child);
    };

    check(check, root_);
    EXPECT_TRUE(root_.ancestors().empty());
}

TEST_F(TreeSitterViewsTest, SiblingsWalkInBothDirections)
{
    auto const fast = first("enumerator");
    EXPECT_EQ(texts(views::nextSiblings(fast)), (std::vector<std::string>{",", "Slow = 2", "}"}));
    EXPECT_EQ(texts(views::nextNamedSiblings(fast)), (std::vector<std::string>{"Slow = 2"}));
    EXPECT_EQ(texts(views::prevSiblings(fast)), (std::vector<std::string>{"{"}));
    EXPECT_TRUE(views::prevNamedSiblings(fast) | ranges::empty);
}

TEST_F(TreeSitterViewsTest, DescendantsArePreorderAndExcludeTheRoot)
{
    auto const list = first("enumerator_list");
    EXPECT_EQ(
        types(views::descendants(list)),
        (std::vector<std::string>{
            "{", "enumerator", "identifier", ",", "enumerator", "identifier", "=", "number_literal", "}"
        })
    );
}

TEST_F(TreeSitterViewsTest, DescendantsSkipPrunedSubtreesButVisitThePrunedNode)
{
    auto const list = first("enumerator_list");
    EXPECT_EQ(
        types(views::descendants(list, ts::ofType("enumerator"))),
        (std::vector<std::string>{"{", "enumerator", ",", "enumerator", "}"})
    );
}

TEST_F(TreeSitterViewsTest, IterateStopsWhenTheStepYieldsNothing)
{
    auto const declarator = first("function_declarator");
    EXPECT_EQ(
        types(views::iterate(declarator, ts::field("declarator"))),
        (std::vector<std::string>{"function_declarator", "identifier"})
    );
    EXPECT_TRUE(views::iterate(std::nullopt, ts::parentOf) | ranges::empty);
}

TEST_F(TreeSitterViewsTest, PredicatesAndProjectionsComposeWithLibfn)
{
    auto const field = first("field_declaration");
    EXPECT_TRUE(ts::ofType("field_declaration", "declaration")(field));
    EXPECT_FALSE(ts::notType("field_declaration")(field));
    EXPECT_EQ((field.childByFieldName("default_value") | fn::transform(ts::textIn(kSource))).value_or(""), "1");
    EXPECT_FALSE((field.childByFieldName("type") | fn::filter(ts::ofType("type_identifier"))).has_value());
    ASSERT_TRUE(field.childByFieldName("type").has_value());
    EXPECT_TRUE(ts::spelledAs(kSource, "int", "long")(*field.childByFieldName("type")));
    EXPECT_EQ(ts::spellingIn(kSource)(*field.childByFieldName("type")), "int");
}

TEST_F(TreeSitterViewsTest, CapturesYieldTuplesPerMatch)
{
    auto const query =
        ts::staticQuery(ts::cppLanguage(), "(field_declaration type: (_) @type declarator: (_) @name)", "type", "name");
    std::vector<std::string> spelled;
    for (auto const& [type, name] : root_ | views::captures(query, "type", "name"))
        spelled.push_back(std::format("{} {}", type.text(kSource), name.text(kSource)));

    EXPECT_EQ(spelled, (std::vector<std::string>{"int x", "int y"}));
}

TEST_F(TreeSitterViewsTest, OptionalCapturesKeepMatchesWithoutTheCapture)
{
    auto const query =
        ts::staticQuery(ts::cppLanguage(), "(enumerator name: (_) @name value: (_)? @value)", "name", "value");
    std::vector<std::string> values;
    for (auto const& [name, value] : root_ | views::optionalCaptures(query, "name", "value")) {
        values.push_back(
            std::format("{}={}", name->text(kSource), (value | fn::transform(ts::textIn(kSource))).value_or("-"))
        );
    }

    EXPECT_EQ(values, (std::vector<std::string>{"Fast=-", "Slow=2"}));

    auto const valueOf = [](auto const& captured) { return std::get<1>(captured); };
    EXPECT_EQ(
        texts(root_ | views::captures(query, "name", "value") | std::views::transform(valueOf)),
        (std::vector<std::string>{"2"})
    );
}

TEST_F(TreeSitterViewsTest, MatchesCanBeIteratedMoreThanOnce)
{
    auto const query = ts::staticQuery(ts::cppLanguage(), "(identifier) @id", "id");
    auto const identifiers = root_ | views::captures(query, "id");
    auto const count = [](auto&& range) {
        return range | ranges::fold(0, [](int total, auto const&) { return total + 1; });
    };
    auto view = identifiers;
    EXPECT_EQ(count(view), 7);
    EXPECT_EQ(count(view), 7);
}

TEST_F(TreeSitterViewsTest, MaxStartDepthLimitsMatchesToDirectChildren)
{
    auto const query = ts::staticQuery(ts::cppLanguage(), "(number_literal) @n", "n");
    ASSERT_TRUE(first("namespace_definition").childByFieldName("body").has_value());
    auto const body = *first("namespace_definition").childByFieldName("body");
    EXPECT_EQ(root_ | views::matches(query) | ranges::fold(0, [](int n, auto const&) { return n + 1; }), 2);
    EXPECT_TRUE(body | views::matches(query, {.maxStartDepth = 1}) | ranges::empty);
}

TEST(TreeSitterQueryTest, ReportsSyntaxErrorsWithOffsets)
{
    auto const query = ts::Query::compile(ts::cppLanguage(), "(identifier");
    ASSERT_FALSE(query.has_value());
    EXPECT_EQ(query.error().kind, ts::QueryErrorKind::Syntax);
    EXPECT_NE(query.error().message.find("offset"), std::string::npos);
}

TEST(TreeSitterQueryTest, ReportsUnknownNodeTypes)
{
    auto const query = ts::Query::compile(ts::cppLanguage(), "(no_such_node) @x");
    ASSERT_FALSE(query.has_value());
    EXPECT_EQ(query.error().kind, ts::QueryErrorKind::NodeType);
    EXPECT_EQ(query.error().offset, 1u);
}

TEST(TreeSitterQueryTest, RejectsPredicatesItCannotEvaluate)
{
    auto const query = ts::Query::compile(ts::cppLanguage(), R"((identifier) @x (#eq? @x "main"))");
    ASSERT_FALSE(query.has_value());
    EXPECT_EQ(query.error().kind, ts::QueryErrorKind::Predicate);
}

TEST(TreeSitterQueryTest, RequireCapturesComposesWithCompile)
{
    auto const missing =
        ts::Query::compile(ts::cppLanguage(), "(identifier) @id") | fn::and_then(ts::requireCaptures("id", "other"));
    ASSERT_FALSE(missing.has_value());
    EXPECT_EQ(missing.error().kind, ts::QueryErrorKind::MissingCapture);
    EXPECT_NE(missing.error().message.find("other"), std::string::npos);
    EXPECT_THROW(std::ignore = ts::staticQuery(ts::cppLanguage(), "(identifier) @id", "other"), std::logic_error);
}

TEST(RangesTest, TerminalsAndCompact)
{
    std::vector<std::optional<int>> const values{1, std::nullopt, 3};
    EXPECT_EQ(values | ranges::compact | std::ranges::to<std::vector>(), (std::vector<int>{1, 3}));
    EXPECT_EQ(values | ranges::compact | ranges::first, 1);
    EXPECT_EQ(values | ranges::compact | ranges::last, 3);
    EXPECT_EQ(values | ranges::compact | ranges::fold(0, std::plus{}), 4);
    EXPECT_TRUE(values | ranges::compact | ranges::any([](int v) { return v == 3; }));
    EXPECT_FALSE(std::vector<int>{} | ranges::first);

    auto calls = 0;
    auto evens = std::vector{1, 2, 3, 4} | ranges::filterMap([&](int v) {
                     ++calls;
                     return v % 2 == 0 ? std::optional{v} : std::nullopt;
                 });
    EXPECT_EQ(evens | std::ranges::to<std::vector>(), (std::vector<int>{2, 4}));
    EXPECT_EQ(calls, 4);
}

TEST(RangesTest, TryEachStopsAtTheFirstError)
{
    std::vector<int> seen;
    auto const result = std::vector{1, 2, 3} | ranges::tryEach([&](int v) -> std::expected<void, std::string> {
                            seen.push_back(v);
                            if (v == 2)
                                return std::unexpected("two");

                            return {};
                        });
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), "two");
    EXPECT_EQ(seen, (std::vector<int>{1, 2}));
}

TEST(MonadicPipeTest, FilterRejectsValuesOfOptionalsAndExpecteds)
{
    auto const even = [](int v) { return v % 2 == 0; };
    EXPECT_EQ(std::optional{2} | fn::filter(even), 2);
    EXPECT_FALSE(std::optional{3} | fn::filter(even));

    auto const odd = std::expected<int, std::string>{3} | fn::filter(even, [](int v) { return std::to_string(v); });
    ASSERT_FALSE(odd.has_value());
    EXPECT_EQ(odd.error(), "3");
}

}  // namespace
