#include "context/type_identity.hpp"
#include "core/types.hpp"
#include "parse/source_processing.hpp"

#include <gtest/gtest.h>

#include <ranges>
#include <string>
#include <string_view>
#include <vector>

namespace vibe::testing {
namespace {

Context
extract(std::string const& code)
{
    auto context = parse::extractContext(SourceText{code}, "types.hpp", DocumentationResolution::Deferred);
    EXPECT_TRUE(context.has_value()) << context.error();

    return context.value_or(Context{});
}

std::vector<TemplateParameter>
typeParameters(std::vector<std::string> const& names)
{
    std::vector<TemplateParameter> parameters;
    parameters.reserve(names.size());
    for (auto const& name : names)
        parameters.push_back({.name = name, .kind = "type"});

    return parameters;
}

}  // namespace

TEST(TypeIdentityTest, ExpandsLayeredAliasTemplatesWithWrittenQualifiers)
{
    auto const context = extract(R"CPP(
        namespace api {
            template <typename T> using Opt = std::optional<T>;
            template <typename T> using MaybeList = Opt<std::vector<T>>;
        }
    )CPP");
    auto const types = type_identity::TypeNormalizer(context);
    EXPECT_EQ(
        types.type(type_identity::TypeSpelling{"MaybeList<int> const&"}, ScopeName{"::api"}, {}),
        "std::optional<std::vector<int>> const&"
    );
    EXPECT_EQ(
        types.type(type_identity::TypeSpelling{"api::Opt<T>"}, ScopeName{""}, typeParameters({"T"})),
        "std::optional<$1>"
    );
    EXPECT_EQ(
        types.type(type_identity::TypeSpelling{"::std::optional<int>"}, ScopeName{"::api"}, {}), "std::optional<int>"
    );
}

TEST(TypeIdentityTest, AppliesQualifiersToTheAliasedType)
{
    auto const context = extract(R"CPP(
        using Pointer = int*;
        using Ref = int&;
        using Name = std::string const;
    )CPP");
    auto const types = type_identity::TypeNormalizer(context);
    EXPECT_EQ(types.type(type_identity::TypeSpelling{"Pointer const"}, ScopeName{""}, {}), "int* const");
    EXPECT_EQ(types.type(type_identity::TypeSpelling{"Ref&&"}, ScopeName{""}, {}), "int&");
    EXPECT_EQ(types.type(type_identity::TypeSpelling{"Name&"}, ScopeName{""}, {}), "std::string const&");
    EXPECT_EQ(types.parameterType(type_identity::TypeSpelling{"Pointer const"}, ScopeName{""}, {}), "int*");
    EXPECT_EQ(types.parameterType(type_identity::TypeSpelling{"int const* const"}, ScopeName{""}, {}), "int const*");
}

TEST(TypeIdentityTest, UsesAliasTemplateDefaults)
{
    auto const context = extract(R"CPP(
        template <typename T, typename A = std::allocator<T>> using List = std::vector<T, A>;
    )CPP");
    auto const types = type_identity::TypeNormalizer(context);
    EXPECT_EQ(
        types.type(type_identity::TypeSpelling{"List<int>"}, ScopeName{""}, {}), "std::vector<int, std::allocator<int>>"
    );
}

TEST(TypeIdentityTest, QualifiesScannedTypesFromTheirScope)
{
    auto const context = extract(R"CPP(
        namespace api {
            struct Reader { using size_type = unsigned; };
            enum class Mode { Fast };
        }
        namespace short_api = api;
        namespace client { using api::Mode; }
    )CPP");
    auto const types = type_identity::TypeNormalizer(context);
    EXPECT_EQ(types.type(type_identity::TypeSpelling{"Reader"}, ScopeName{"::api"}, {}), "::api::Reader");
    EXPECT_EQ(types.type(type_identity::TypeSpelling{"size_type"}, ScopeName{"::api::Reader"}, {}), "unsigned");
    EXPECT_EQ(
        types.type(type_identity::TypeSpelling{"short_api::Reader const*"}, ScopeName{""}, {}), "::api::Reader const*"
    );
    EXPECT_EQ(types.type(type_identity::TypeSpelling{"Mode"}, ScopeName{"::client"}, {}), "::api::Mode");
    EXPECT_EQ(types.type(type_identity::TypeSpelling{"Unknown"}, ScopeName{"::api"}, {}), "Unknown");
}

TEST(TypeIdentityTest, FindsTypesThroughInlineNamespaces)
{
    auto const context = extract(R"CPP(
        namespace api { inline namespace v1 { struct Widget {}; } }
    )CPP");
    auto const types = type_identity::TypeNormalizer(context);
    EXPECT_EQ(types.type(type_identity::TypeSpelling{"api::Widget"}, ScopeName{""}, {}), "::api::v1::Widget");
    EXPECT_EQ(types.type(type_identity::TypeSpelling{"Widget"}, ScopeName{"::api::v1"}, {}), "::api::v1::Widget");
}

TEST(TypeIdentityTest, RepeatedUsingDirectivesAreTriedOnce)
{
    // Each alias is found only through a directive. Trying every repetition at each level would take 200^4 lookups.
    std::string source = R"CPP(
        namespace a { struct First {}; }
        namespace b { using Second = First; }
        namespace c { using Third = Second; }
        namespace d { using Fourth = Third; }
    )CPP";
    static constexpr std::string_view kDirectives =
        "using namespace a; using namespace b; using namespace c; using namespace d;\n";
    source.append_range(std::views::repeat(kDirectives, 200) | std::views::join);

    auto const context = extract(source);
    auto const types = type_identity::TypeNormalizer(context);
    EXPECT_EQ(types.type(type_identity::TypeSpelling{"Fourth&"}, ScopeName{""}, {}), "::a::First&");
}

TEST(TypeIdentityTest, FindsTypesThroughUsingDirectives)
{
    auto const context = extract(R"CPP(
        namespace api { struct Widget {}; }
        namespace other { struct Widget {}; struct Gadget {}; }
        namespace client { using namespace api; }
        namespace both { using namespace api; using namespace other; }
        namespace mine { struct Widget {}; using namespace api; }
    )CPP");
    auto const types = type_identity::TypeNormalizer(context);
    EXPECT_EQ(types.type(type_identity::TypeSpelling{"Widget"}, ScopeName{"::client"}, {}), "::api::Widget");
    EXPECT_EQ(types.type(type_identity::TypeSpelling{"Widget"}, ScopeName{"::client::nested"}, {}), "::api::Widget");
    EXPECT_EQ(types.type(type_identity::TypeSpelling{"Widget"}, ScopeName{"::both"}, {}), "Widget");
    EXPECT_EQ(types.type(type_identity::TypeSpelling{"Gadget"}, ScopeName{"::both"}, {}), "::other::Gadget");
    EXPECT_EQ(types.type(type_identity::TypeSpelling{"Widget"}, ScopeName{"::mine"}, {}), "::mine::Widget");
    EXPECT_EQ(types.type(type_identity::TypeSpelling{"Widget"}, ScopeName{""}, {}), "Widget");
}

TEST(TypeIdentityTest, ResolvesDependentAndInjectedNamesInClassTemplates)
{
    auto const context = extract(R"CPP(
        namespace api {
            struct Vec { using value_type = int; };
            template <class C> using Elem = typename C::value_type;
            template <class T> struct Box { using value_type = typename T::value_type; struct Inner {}; };
            template <class T> struct Plain { using value_type = T*; };
            template <> struct Box<char> { using value_type = long; };
        }
    )CPP");
    auto const types = type_identity::TypeNormalizer(context);
    auto const box = typeParameters({"T"});
    EXPECT_EQ(types.type(type_identity::TypeSpelling{"Elem<Vec>"}, ScopeName{"::api"}, {}), "int");
    EXPECT_EQ(types.type(type_identity::TypeSpelling{"value_type"}, ScopeName{"::api::Box"}, box), "$1::value_type");
    EXPECT_EQ(types.type(type_identity::TypeSpelling{"Box"}, ScopeName{"::api::Box"}, box), "::api::Box<$1>");
    EXPECT_EQ(
        types.type(type_identity::TypeSpelling{"Box const&"}, ScopeName{"::api::Box::Inner"}, box),
        "::api::Box<$1> const&"
    );
    EXPECT_EQ(types.type(type_identity::TypeSpelling{"Box"}, ScopeName{"::api::Box<char>"}, {}), "::api::Box<char>");
    EXPECT_EQ(types.type(type_identity::TypeSpelling{"Box"}, ScopeName{"::api"}, {}), "::api::Box");
    EXPECT_EQ(
        types.type(type_identity::TypeSpelling{"Box<U>::value_type"}, ScopeName{"::api"}, typeParameters({"U"})),
        "$1::value_type"
    );

    // `Box` has a scanned specialization, so `Box<int>::value_type` might not be the primary's member.
    EXPECT_EQ(
        types.type(type_identity::TypeSpelling{"Box<int>::value_type"}, ScopeName{"::api"}, {}),
        "::api::Box<int>::value_type"
    );
    EXPECT_EQ(types.type(type_identity::TypeSpelling{"Plain<int>::value_type"}, ScopeName{"::api"}, {}), "int*");
}

TEST(TypeIdentityTest, LeavesDisagreeingAndCyclicAliasesAsWritten)
{
    auto const first = extract("using Handle = int; using Loop = Back; using Back = Loop;");
    auto const second = extract("using Handle = long;");
    auto const contexts = std::vector<Context>{first, second};
    auto const types = type_identity::TypeNormalizer(contexts);
    EXPECT_EQ(types.type(type_identity::TypeSpelling{"Handle"}, ScopeName{""}, {}), "Handle");
    EXPECT_FALSE(types.type(type_identity::TypeSpelling{"Loop"}, ScopeName{""}, {}).empty());
}

TEST(TypeIdentityTest, SplitsNamesOutsideTemplateArguments)
{
    using type_identity::baseName;
    using type_identity::enclosingScope;
    using type_identity::splitQualified;

    EXPECT_EQ(enclosingScope("::api::Box<std::string>::put"), "::api::Box<std::string>");
    EXPECT_EQ(enclosingScope("::api::Box<std::map<int, std::string>>"), "::api");
    EXPECT_EQ(enclosingScope("::api"), "");
    EXPECT_EQ(enclosingScope("put"), "");
    EXPECT_EQ(baseName("::api::Box<std::string>"), "Box");
    EXPECT_EQ(baseName("put"), "put");
    EXPECT_EQ(
        splitQualified("::api::Box<std::string>::Inner"),
        (std::vector<std::string_view>{"api", "Box<std::string>", "Inner"})
    );
}

TEST(TypeIdentityTest, ListsEnclosingScopesInnermostFirst)
{
    using Scopes = std::vector<std::string_view>;
    EXPECT_EQ(
        type_identity::enclosingScopes("::api::Box<a::T>::Inner"),
        (Scopes{"::api::Box<a::T>::Inner", "::api::Box<a::T>", "::api", ""})
    );
    EXPECT_EQ(type_identity::enclosingScopes(""), Scopes{""});
}

TEST(TypeIdentityTest, RenamesTemplateParametersInExpressions)
{
    auto const parameters = typeParameters({"T", "U"});
    EXPECT_EQ(
        type_identity::TypeNormalizer::expression("std::same_as<T,  U> && T::value && x.T", parameters),
        "std::same_as<$1, $2> && $1::value && x.T"
    );
}

}  // namespace vibe::testing
