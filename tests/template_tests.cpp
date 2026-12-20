#include "render/template_engine.hpp"

#include <gtest/gtest.h>
#include <inja/inja.hpp>

#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace vibe::testing {

class TemplateEngineTest : public ::testing::Test {
protected:
    TemplateEngine engine_;

    std::string
    render(std::string const& tmpl, inja::json const& data)
    {
        auto result = engine_.renderString(TemplateText{tmpl}, data);
        EXPECT_TRUE(result.has_value()) << result.error();

        return result ? std::move(result).value().value_of() : std::string{};
    }
};

TEST_F(TemplateEngineTest, EscapesInlineCodeInDocumentationTextOnce)
{
    auto const data = inja::json{{"text", "Maps `Node -> optional<Node>` & keeps `&lt;` and @c a<b literal"}};
    auto const result = render("{{ renderDocText(text) }}", data);
    EXPECT_EQ(
        result,
        "Maps <code>Node -&gt; optional&lt;Node&gt;</code> &amp; keeps <code>&amp;lt;</code> and "
        "<code>a&lt;b</code> literal"
    );
}

TEST_F(TemplateEngineTest, RendersLinesStartingWithBraceOrHashLiterally)
{
    auto const data = inja::json{{"name", "Widget"}};
    auto const result = render("class {{ name }}\n{\n## heading\n};\n", data);
    EXPECT_EQ(result, "class Widget\n{\n## heading\n};\n");
}

TEST_F(TemplateEngineTest, GroupsArrayIndicesByExactStringKeyInInputOrder)
{
    auto const data = inja::json::parse(R"JSON({
        "members": [
            {"owner": "::api::A", "name": "first"},
            {"owner": "::api::B", "name": "unrelated"},
            {"owner": "::api::A", "name": "second"},
            {"name": "unowned"},
            {"owner": null, "name": "unknown"}
        ],
        "owner": "::api::A"
    })JSON");
    auto const result = render(
        R"INJA({% set groups = groupIndices(members, "owner") %}{% for index in at(groups, owner) %}{% set member = at(members, index) %}{{ member.name }}|{% endfor %}{{ length(groups) }})INJA",
        data
    );
    EXPECT_EQ(result, "first|second|2");
}

TEST_F(TemplateEngineTest, DisplayNameIsAPlainTextTransform)
{
    auto const data = inja::json{{"root", "::sample"}};
    EXPECT_EQ(
        render("{{ displayName(\"::sample::test::tests::proposal::verify\", root) }}", data),
        "test::tests::proposal::verify"
    );
    EXPECT_EQ(render("{{ displayName(\"ViewFor<::sample::Counter>\", root) }}", data), "ViewFor<Counter>");
    EXPECT_EQ(render("{{ displayName(\"::other::sample::Counter\", root) }}", data), "::other::sample::Counter");
    EXPECT_EQ(render("{{ displayName(\"::sample::A&B\", root) }}", data), "A&B");
}

TEST_F(TemplateEngineTest, RequirementExpressionRemovesOnlyTheEnclosingRequiresWrapper)
{
    auto const expression = "{{ requirementExpression(clause) }}";
    EXPECT_EQ(render(expression, {{"clause", "requires(!OtherIsConst || IsConst)"}}), "!OtherIsConst || IsConst");
    EXPECT_EQ(render(expression, {{"clause", "requires SafeToCast<T>"}}), "SafeToCast<T>");
    EXPECT_EQ(render(expression, {{"clause", "requires (A) || (B)"}}), "(A) || (B)");
    EXPECT_EQ(
        render(expression, {{"clause", "requires requires(T value) { value + value; }"}}),
        "requires(T value) { value + value; }"
    );
}

TEST_F(TemplateEngineTest, RequirementFormattingCollapsesSourceIndentationAndSeparatesLogicalBranches)
{
    auto const expression = "{{ formatRequirementExpression(requirementExpression(clause)) }}";
    EXPECT_EQ(
        render(
            expression,
            {{"clause",
              "requires(\n    (!OtherIsConst || IsConst) &&\n"
              "            !static_cast<bool>(std::is_same_v<Iterator, OtherIterator>))"}}
        ),
        "(!OtherIsConst || IsConst)\n&& !static_cast<bool>(std::is_same_v<Iterator, OtherIterator>)"
    );
    EXPECT_EQ(render(expression, {{"clause", "requires(A || B && C)"}}), "A\n|| B\n&& C");
    EXPECT_EQ(
        render(expression, {{"clause", "requires std::same_as<T&&, U> && check(\"a || b\")"}}),
        "std::same_as<T&&, U>\n&& check(\"a || b\")"
    );
}

TEST_F(TemplateEngineTest, LinkedRequirementReferencesLocalTemplateParameterRows)
{
    auto const data = inja::json::parse(R"JSON({
        "expression": "OtherIsConst && Concept<T>",
        "scope": "::example::Record",
        "declarations": {},
        "pages": {},
        "parameters": [{"name": "OtherIsConst"}, {"name": "T"}],
        "root": ""
    })JSON");
    EXPECT_EQ(
        render(
            "{{ linkedType(expression, scope, declarations, pages, parameters, root, \"member\", "
            "7) }}",
            data
        ),
        "<a href=\"#member-7-tparam-0\">OtherIsConst</a> &amp;&amp; Concept&lt;<a "
        "href=\"#member-7-tparam-1\">T</a>&gt;"
    );
}

TEST_F(TemplateEngineTest, LinkedRequirementReferencesEnclosingRecordTemplateParameters)
{
    auto const data = inja::json::parse(R"JSON({
        "expression": "OtherIsConst && IsConst && Iterator",
        "scope": "::sample::detail::AgedContainerIterator",
        "declarations": {},
        "pages": {},
        "parameters": [{"name": "OtherIsConst"}],
        "recordParameters": [{"name": "IsConst"}, {"name": "Iterator"}],
        "root": ""
    })JSON");
    EXPECT_EQ(
        render(
            "{{ linkedType(expression, scope, declarations, pages, parameters, root, \"member\", "
            "1, recordParameters, "
            "\"class\", scope) }}",
            data
        ),
        "<a href=\"#member-1-tparam-0\">OtherIsConst</a> &amp;&amp; "
        "<a href=\"#class-::sample::detail::AgedContainerIterator-tparam-0\">IsConst</a> &amp;&amp; "
        "<a href=\"#class-::sample::detail::AgedContainerIterator-tparam-1\">Iterator</a>"
    );
}

TEST_F(TemplateEngineTest, DisplayNameTrimsRootSeparatorsAndKeepsLongerNames)
{
    auto const name = "{{ displayName(name, root) }}";
    EXPECT_EQ(render(name, {{"name", "::api::inner"}, {"root", "api::inner::"}}), "inner");
    EXPECT_EQ(render(name, {{"name", "my_::api::B"}, {"root", "api"}}), "my_::api::B");
    EXPECT_EQ(render(name, {{"name", "std::pair<::api::A, ::api::B>"}, {"root", "::api"}}), "std::pair<A, B>");
}

TEST_F(TemplateEngineTest, RequirementExpressionKeepsClausesItCannotUnwrap)
{
    auto const expression = "{{ requirementExpression(clause) }}";
    EXPECT_EQ(render(expression, {{"clause", "requiresFoo<T>"}}), "requiresFoo<T>");
    EXPECT_EQ(render(expression, {{"clause", "requires"}}), "");
    EXPECT_EQ(render(expression, {{"clause", "requires ()"}}), "");
    EXPECT_EQ(render(expression, {{"clause", "requires (f(\"\\\")\") && g)"}}), "f(\"\\\")\") && g");
    EXPECT_EQ(render(expression, {{"clause", "requires (f(')') && g)"}}), "f(')') && g");
    EXPECT_EQ(render(expression, {{"clause", "requires (f(\"(\")"}}), "(f(\"(\")");
}

TEST_F(TemplateEngineTest, RequirementFormattingSplitsOnlyTopLevelOperators)
{
    auto const format = "{{ formatRequirementExpression(expression) }}";
    for (auto const& [input, expected] : std::vector<std::pair<std::string, std::string>>{
             {"a) && b", "a)\n&& b"},
             {"a} && b", "a}\n&& b"},
             {"a] && b", "a]\n&& b"},
             {"a > b && c", "a > b\n&& c"},
             {"a < b && c", "a < b\n&& c"},
             {"a & b && c", "a & b\n&& c"},
             {"a | b || c", "a | b\n|| c"},
             {"a &&", "a\n&&"},
             {"a<b> && c", "a<b>\n&& c"},
             {"{a && b} && c", "{a && b}\n&& c"},
             {"v[a && b] && c", "v[a && b]\n&& c"},
             {"f_<a && b> && c", "f_<a && b>\n&& c"},
             {"ns::<a && b> && c", "ns::<a && b>\n&& c"},
             {"A<B><C && D> && E", "A<B><C && D>\n&& E"},
             {R"(f("\" && x") && y)", "f(\"\\\" && x\")\n&& y"},
             {"a &", "a &"},
             {"a |", "a |"},
             {"<a && b> && c", "<a\n&& b>\n&& c"},
             {"x <b && c", "x <b\n&& c"},
         }) {
        EXPECT_EQ(render(format, {{"expression", input}}), expected) << input;
    }
}

TEST_F(TemplateEngineTest, RendersInlineDocCommandsOnlyWhenWellFormed)
{
    auto const text = "{{ renderDocText(text) }}";
    for (auto const& [input, expected] : std::vector<std::pair<std::string, std::string>>{
             {"Use @@c raw and \\\\c raw.", "Use @@c raw and \\c raw."},
             {"Use @c\tvalue.", "Use <code>value</code>."},
             {"Use @cx here.", "Use @cx here."},
             {"Ends with @c", "Ends with @c"},
             {"Use @c\nnext", "Use @c\nnext"},
             {"Use @c ... here", "Use @c ... here"},
             {"Use @b bold, @em emphasis; @p param!",
              "Use <strong>bold</strong>, <em>emphasis</em>; <code>param</code>!"},
             {"Ends with @c ", "Ends with @c"},
             {"Use @c  \nnext", "Use @c<br />\nnext"},
         }) {
        EXPECT_EQ(render(text, {{"text", input}}), expected) << input;
    }
}

TEST_F(TemplateEngineTest, SkipsInvalidAndOverlappingDocumentationRanges)
{
    auto const data = inja::json::parse(R"JSON({
        "doc": {
            "description": "abcde",
            "descriptionReferences": [
                {"offset": 1, "length": 2, "label": "middle", "targetPage": "guide"},
                {"offset": 2, "length": 1, "label": "overlap"},
                {"offset": 5, "length": 1, "label": "past-end"}
            ]
        },
        "pages": {}
    })JSON");
    auto const html = render("{{ renderDocumentation(doc, \"description\", pages) }}", data);
    EXPECT_NE(html.find("middle"), std::string::npos);
    EXPECT_EQ(html.find("overlap"), std::string::npos);
    EXPECT_EQ(html.find("past-end"), std::string::npos);
    EXPECT_NE(html.find("de"), std::string::npos);
}

TEST_F(TemplateEngineTest, RendersAdjacentDocumentationRanges)
{
    auto const data = inja::json::parse(R"JSON({
        "doc": {
            "description": "abcde",
            "descriptionReferences": [
                {"offset": 1, "length": 2, "label": "first", "targetPage": "guide"},
                {"offset": 3, "length": 1, "label": "second", "targetPage": "guide"}
            ]
        },
        "pages": {}
    })JSON");
    auto const html = render("{{ renderDocumentation(doc, \"description\", pages) }}", data);
    EXPECT_NE(html.find("first"), std::string::npos) << html;
    EXPECT_NE(html.find("second"), std::string::npos) << html;
}

TEST_F(TemplateEngineTest, NumbersIncludedCodeLinesAndStripsCarriageReturns)
{
    auto const data = inja::json::parse(R"JSON({
        "doc": {
            "description": "",
            "includedCode": [{
                "file": "example.cpp", "code": "first\r\nsecond\n", "lineNumbers": true,
                "targetLocation": {"file": "example.cpp", "start": {"line": 7, "column": 1, "byte": 0}}
            }]
        },
        "pages": {}
    })JSON");
    auto const html = render("{{ renderDocumentation(doc, \"description\", pages) }}", data);
    EXPECT_NE(html.find("first"), std::string::npos);
    EXPECT_NE(html.find("second"), std::string::npos);
    EXPECT_EQ(html.find('\r'), std::string::npos);
    EXPECT_NE(html.find(">7<"), std::string::npos);
    EXPECT_NE(html.find(">8<"), std::string::npos);
}

class ReplaceFunctionTest
    : public TemplateEngineTest,
      public ::testing::WithParamInterface<std::tuple<std::string, std::string, std::string, std::string>> {};

TEST_P(ReplaceFunctionTest, ReplacesEveryOccurrence)
{
    auto [input, search, replacement, expected] = GetParam();

    inja::json data;
    data["input"] = input;
    data["search"] = search;
    data["replacement"] = replacement;

    std::string const result = render("{{ replace(input, search, replacement) }}", data);
    EXPECT_EQ(result, expected);
}

INSTANTIATE_TEST_SUITE_P(
    ReplaceTests,
    ReplaceFunctionTest,
    ::testing::Values(
        std::make_tuple("hello world", "world", "universe", "hello universe"),
        std::make_tuple("test test test", "test", "check", "check check check"),
        std::make_tuple("nothing to replace", "xyz", "abc", "nothing to replace"),
        std::make_tuple("", "anything", "something", ""),
        std::make_tuple("special chars: $$", "$$", "##", "special chars: ##")
    )
);

class SplitCallbackTest : public TemplateEngineTest {};

TEST_F(SplitCallbackTest, SplitByComma)
{
    inja::json data;
    data["text"] = "apple,banana,cherry";
    data["delimiter"] = ",";

    std::string const result = render("{% for item in split(text, delimiter) %}{{ item }}|{% endfor %}", data);
    EXPECT_EQ(result, "apple|banana|cherry|");
}

TEST_F(SplitCallbackTest, SplitBySpace)
{
    inja::json data;
    data["text"] = "hello world test";
    data["delimiter"] = " ";

    std::string const result = render("{% for item in split(text, delimiter) %}{{ item }}|{% endfor %}", data);
    EXPECT_EQ(result, "hello|world|test|");
}

TEST_F(SplitCallbackTest, SplitNoDelimiter)
{
    inja::json data;
    data["text"] = "single";
    data["delimiter"] = ",";

    std::string const result = render("{% for item in split(text, delimiter) %}{{ item }}|{% endfor %}", data);
    EXPECT_EQ(result, "single|");
}

TEST_F(SplitCallbackTest, SplitEmptyString)
{
    inja::json data;
    data["text"] = "";
    data["delimiter"] = ",";

    std::string const result = render("{% for item in split(text, delimiter) %}{{ item }}|{% endfor %}", data);
    EXPECT_EQ(result, "|");  // One empty string in the result
}

class MatchesCallbackTest
    : public TemplateEngineTest,
      public ::testing::WithParamInterface<std::tuple<std::string, std::string, bool>> {};

TEST_P(MatchesCallbackTest, MatchesCallback)
{
    auto [input, pattern, expected] = GetParam();

    inja::json data;
    data["input"] = input;
    data["pattern"] = pattern;

    std::string const result = render("{% if matches(input, pattern) %}true{% else %}false{% endif %}", data);
    EXPECT_EQ(result, expected ? "true" : "false");
}

INSTANTIATE_TEST_SUITE_P(
    MatchesTests,
    MatchesCallbackTest,
    ::testing::Values(
        std::make_tuple("hello123", "\\d+", true),
        std::make_tuple("hello", "\\d+", false),
        std::make_tuple("email@example.com", "[a-zA-Z0-9._%+-]+@[a-zA-Z0-9.-]+\\.[a-zA-Z]{2,}", true),
        std::make_tuple("not-an-email", "[a-zA-Z0-9._%+-]+@[a-zA-Z0-9.-]+\\.[a-zA-Z]{2,}", false),
        std::make_tuple("test123TEST", "[a-z]+\\d+[A-Z]+", true)
    )
);

class ContainsCallbackTest
    : public TemplateEngineTest,
      public ::testing::WithParamInterface<std::tuple<std::string, std::string, bool>> {};

TEST_P(ContainsCallbackTest, ContainsCallback)
{
    auto [input, substring, expected] = GetParam();

    inja::json data;
    data["input"] = input;
    data["substring"] = substring;

    std::string const result = render("{% if contains(input, substring) %}true{% else %}false{% endif %}", data);
    EXPECT_EQ(result, expected ? "true" : "false");
}

INSTANTIATE_TEST_SUITE_P(
    ContainsTests,
    ContainsCallbackTest,
    ::testing::Values(
        std::make_tuple("hello world", "world", true),
        std::make_tuple("testing", "test", true),
        std::make_tuple("apple", "banana", false),
        std::make_tuple("", "anything", false),
        std::make_tuple("case sensitive", "CASE", false)
    )
);

class StartsWithCallbackTest
    : public TemplateEngineTest,
      public ::testing::WithParamInterface<std::tuple<std::string, std::string, bool>> {};

TEST_P(StartsWithCallbackTest, StartsWithCallback)
{
    auto [input, prefix, expected] = GetParam();

    inja::json data;
    data["input"] = input;
    data["prefix"] = prefix;

    std::string const result = render("{% if startsWith(input, prefix) %}true{% else %}false{% endif %}", data);
    EXPECT_EQ(result, expected ? "true" : "false");
}

INSTANTIATE_TEST_SUITE_P(
    StartsWithTests,
    StartsWithCallbackTest,
    ::testing::Values(
        std::make_tuple("hello world", "hello", true),
        std::make_tuple("testing123", "test", true),
        std::make_tuple("apple", "app", true),
        std::make_tuple("apple", "ple", false),
        std::make_tuple("", "anything", false),
        std::make_tuple("case sensitive", "CASE", false)
    )
);

class TemplateEngineIntegrationTest : public TemplateEngineTest {};

TEST_F(TemplateEngineIntegrationTest, ProcessingArrays)
{
    inja::json data;
    data["classes"] = {
        {{"name", "StringUtil"}, {"namespace", "utils"}, {"methods", 5}},
        {{"name", "FileSystem"}, {"namespace", "io"}, {"methods", 8}},
        {{"name", "JsonParser"}, {"namespace", "utils"}, {"methods", 3}},
    };

    std::string const templateStr = R"(
Utils classes:
{% for class in classes %}
  {% if contains(class.namespace, "utils") %}
    - {{ class.name }} ({{ class.methods }} methods)
  {% endif %}
{% endfor %}

IO classes:
{% for class in classes %}
  {% if startsWith(class.namespace, "io") %}
    - {{ class.name }} ({{ class.methods }} methods)
  {% endif %}
{% endfor %}
    )";

    std::string const result = render(templateStr, data);

    EXPECT_TRUE(result.contains("- StringUtil (5 methods)"));
    EXPECT_TRUE(result.contains("- JsonParser (3 methods)"));
    EXPECT_TRUE(result.contains("- FileSystem (8 methods)"));
}

}  // namespace vibe::testing
