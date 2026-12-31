#include "analysis/branch_states.hpp"
#include "analysis/compilation_database.hpp"
#include "analysis/detail/branch_expression.hpp"
#include "analysis/detail/type_parser.hpp"
#include "analysis/discovery.hpp"
#include "analysis/flow.hpp"
#include "analysis/model_index.hpp"
#include "analysis/node_key.hpp"
#include "analysis/resolver.hpp"
#include "analysis/syntax.hpp"
#include "analysis/type_ref.hpp"
#include "context/scope_lookup.hpp"
#include "context/symbol_resolver.hpp"
#include "context/type_identity.hpp"
#include "core/types.hpp"
#include "lua/detail/conversions.hpp"
#include "lua/detail/native_context_lua.hpp"
#include "lua/detail/plain_value.hpp"
#include "parse/source_processing.hpp"
#include "render/serialization.hpp"
#include "temp_directory.hpp"
#include "util/treesitter.hpp"
#include "util/treesitter_node.hpp"
#include "util/treesitter_views.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <nlohmann/json_fwd.hpp>
#include <sol/sol.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <limits>
#include <memory>
#include <optional>
#include <ranges>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace vibe::testing {

using analysis::Flow;
using analysis::parseType;
using analysis::TypeRef;

TEST(ModelIndexTest, SplitsQualifiedNamesOutsideTemplateArguments)
{
    EXPECT_EQ(analysis::parentScope("::api::Outer<std::pair<A::B, C>>::Inner"), "::api::Outer<std::pair<A::B, C>>");
    EXPECT_EQ(analysis::parentScope("::api::Thing"), "::api");
    EXPECT_EQ(analysis::parentScope("::Thing"), "");
    EXPECT_EQ(analysis::lastComponent("::api::Outer<int>"), "Outer");
    EXPECT_EQ(analysis::lastComponent("::api::Thing  "), "Thing");
}

TEST(SymbolResolverTest, ChoosesEarliestLocationByFileThenByte)
{
    std::vector<SourceRange> const locations{
        {.file = "b.cpp", .start = {.byte = 1}},
        {.file = "a.cpp", .start = {.byte = 20}},
        {.file = "a.cpp", .start = {.byte = 5}},
    };
    auto const* first = symbol_resolution::primaryLocation(locations);
    ASSERT_NE(first, nullptr);
    EXPECT_EQ(first->file, "a.cpp");
    EXPECT_EQ(first->start.byte, 5);
    EXPECT_EQ(symbol_resolution::primaryLocation({}), nullptr);

    std::vector<SourceRange> const tied{
        {.file = "a.cpp", .start = {.byte = 5, .line = 1}},
        {.file = "a.cpp", .start = {.byte = 5, .line = 2}},
    };
    EXPECT_EQ(symbol_resolution::primaryLocation(tied)->start.line, 1);
}

TEST(ModelIndexTest, CountsDefaultArgumentsAndParameterPacks)
{
    auto const context =
        parse::extractContext(
            SourceText{R"(
void plain(int a, long b = 1);
void typedPack(int a, double... values);
template <class... T> void namedPack(int a, T... values);
void variadic(int a, ...);
)"},
            "model.cpp"
        )
            .value();
    analysis::ModelIndex const index(context);
    for (auto const& [name, minimum, variadic] : std::vector<std::tuple<std::string_view, std::size_t, bool>>{
             {"::plain", 1, false},
             {"::typedPack", 1, true},
             {"::namedPack", 1, true},
             {"::variadic", 1, true},
         }) {
        auto const* overloads = index.functions(name);
        ASSERT_NE(overloads, nullptr) << name;
        ASSERT_EQ(overloads->size(), 1) << name;
        EXPECT_EQ(overloads->front().minArgs, minimum) << name;
        EXPECT_EQ(overloads->front().maxArgs == std::numeric_limits<std::size_t>::max(), variadic) << name;
    }
}

TEST(ModelIndexTest, FindsGlobalsAndMethodsByShortName)
{
    auto const context =
        parse::extractContext(
            SourceText{R"(
namespace api { int status; struct Service { int run(); }; }
namespace other { long status; struct Worker { long run(); }; }
)"},
            "model.cpp"
        )
            .value();
    analysis::ModelIndex const index(context);

    auto const& globals = index.globalsNamed("status");
    ASSERT_EQ(globals.size(), 2);
    EXPECT_NE(globals[0]->name, globals[1]->name);
    EXPECT_TRUE(index.globalsNamed("absent").empty());

    auto const& methods = index.methodsNamed("run");
    ASSERT_EQ(methods.size(), 2);
    EXPECT_NE(methods[0]->record, methods[1]->record);
    EXPECT_TRUE(index.methodsNamed("absent").empty());
}

TEST(ModelIndexTest, KnowsEveryKindOfDeclaration)
{
    auto const context =
        parse::extractContext(
            SourceText{R"(
namespace api { struct Record {}; using Alias = int; enum class Kind { One }; void call(); int value; }
)"},
            "model.cpp"
        )
            .value();
    analysis::ModelIndex const index(context);
    for (auto const* name : {"::api", "::api::Record", "::api::Alias", "::api::Kind", "::api::call", "::api::value"})
        EXPECT_TRUE(index.isDeclared(name)) << name;

    EXPECT_FALSE(index.isDeclared("::api::absent"));
    EXPECT_FALSE(index.isDeclared("::Record"));
}

TEST(SourceProcessingTest, EncodesMarkdownPagePathBoundaries)
{
    auto const context = parse::extractContext(SourceText{"# Page\n![icon](logo.svg)\n"}, "aAzZ09-_.md").value();
    ASSERT_EQ(context.pages.size(), 1);
    auto const& page = context.pages.front();
    EXPECT_EQ(
        page.id,
        "md_aAzZ09_2d_5f_2e"
        "md"
    );
    EXPECT_EQ(page.title, "Page");
    EXPECT_TRUE(page.titleFromHeading);
    ASSERT_EQ(page.images.size(), 1);
    EXPECT_EQ(page.images[0].url, "logo.svg");
    ASSERT_EQ(context.files.size(), 1);
    EXPECT_EQ(context.files[0].locations[0].end.byte, 25);
    EXPECT_EQ(context.files[0].locations[0].end.line, 3);
    EXPECT_EQ(context.files[0].locations[0].end.column, 1);

    auto const longExtension = parse::extractContext(SourceText{"No heading."}, "guide.markdown").value();
    ASSERT_EQ(longExtension.pages.size(), 1);
    EXPECT_EQ(longExtension.pages[0].title, "guide");
    EXPECT_EQ(longExtension.pages[0].id, "md_guide_2emarkdown");
}

TEST(SourceProcessingTest, OmitsFileMetadataWhenNoPathIsGiven)
{
    auto const anonymous = parse::extractContext(SourceText{"int answer();"}).value();
    EXPECT_TRUE(anonymous.files.empty());
    ASSERT_EQ(anonymous.functions.size(), 1);
    ASSERT_EQ(anonymous.functions[0].locations.size(), 1);
    EXPECT_TRUE(anonymous.functions[0].locations[0].file.empty());

    auto const named = parse::extractContext(SourceText{"int answer();"}, "answer.cpp").value();
    ASSERT_EQ(named.files.size(), 1);
    EXPECT_EQ(named.files[0].name, "answer.cpp");
    ASSERT_EQ(named.functions.size(), 1);
    ASSERT_EQ(named.functions[0].locations.size(), 1);
    EXPECT_EQ(named.functions[0].locations[0].file, "answer.cpp");
}

TEST(SourceProcessingTest, ResolvesAnonymousSourceDocumentationOnlyWhenRequested)
{
    auto const source = SourceText{"/** @brief See @ref target. */ void f(); void target();"};
    auto const immediate = parse::extractContext(source, {}, DocumentationResolution::Immediate).value();
    auto const deferred = parse::extractContext(source, {}, DocumentationResolution::Deferred).value();
    ASSERT_EQ(immediate.functions.size(), 2);
    ASSERT_EQ(deferred.functions.size(), 2);
    ASSERT_TRUE(immediate.functions[0].doc.has_value());
    ASSERT_TRUE(deferred.functions[0].doc.has_value());
    ASSERT_EQ(immediate.functions[0].doc->briefReferences.size(), 1);
    ASSERT_EQ(deferred.functions[0].doc->briefReferences.size(), 1);
    EXPECT_TRUE(immediate.functions[0].doc->briefReferences[0].targetLocation.has_value());
    EXPECT_FALSE(deferred.functions[0].doc->briefReferences[0].targetLocation.has_value());
}

TEST(SerializationTest, ReportsDocumentationCoverageAsAPercentage)
{
    inja::json const empty = Context{};
    EXPECT_DOUBLE_EQ(empty.at("statistics").at("coverage").get<double>(), 0.0);

    auto const context =
        parse::extractContext(SourceText{"/// Documented.\nint f();\nint g();\n"}, "coverage.cpp").value();
    inja::json const json = context;
    auto const& statistics = json.at("statistics");
    auto const total = statistics.at("totalEntities").get<std::size_t>();
    auto const documented = statistics.at("documentedEntities").get<std::size_t>();
    ASSERT_GT(total, documented);
    ASSERT_GT(documented, 0);
    EXPECT_DOUBLE_EQ(statistics.at("coverage").get<double>(), 100.0 * documented / total);
    EXPECT_EQ(statistics.at("undocumentedEntities").get<std::size_t>(), total - documented);
}

TEST(SerializationTest, PreservesTagReferencesAndCopyDirectiveKinds)
{
    Document doc;
    doc.tags.push_back({.kind = "see", .description = "See target"});
    doc.tagReferences.push_back({DocumentationReference{.target = "target", .label = "target"}});
    for (auto const kind : {
             DocumentationCopyKind::All,
             DocumentationCopyKind::Brief,
             DocumentationCopyKind::Details,
         })
        doc.copyDirectives.push_back({.kind = kind, .target = "source"});

    inja::json const json = doc;
    ASSERT_EQ(json.at("tags").size(), 1);
    EXPECT_EQ(json.at("tags")[0].at("references")[0].at("target"), "target");
    ASSERT_EQ(json.at("copyDirectives").size(), 3);
    EXPECT_EQ(json.at("copyDirectives")[0].at("kind"), "copydoc");
    EXPECT_EQ(json.at("copyDirectives")[1].at("kind"), "copybrief");
    EXPECT_EQ(json.at("copyDirectives")[2].at("kind"), "copydetails");
}

TEST(LuaConversionTest, ConvertsDenseArraysAndSparseObjects)
{
    sol::state lua;
    lua.open_libraries(sol::lib::base);
    auto const dense = lua.script(R"(return {"text", 12, 1.5, true, {"nested"}, function() end})").get<sol::table>();
    EXPECT_EQ(
        lua::detail::luaTableToJson(dense), nlohmann::json::parse(R"JSON(["text",12,1.5,true,["nested"],null])JSON")
    );

    auto const sparse = lua.script(R"(return {[0] = "zero", [2] = 2, key = false})").get<sol::table>();
    EXPECT_EQ(lua::detail::luaTableToJson(sparse), nlohmann::json::parse(R"JSON({"0":"zero","2":2,"key":false})JSON"));
    auto const hole = lua.script(R"(return {[1] = "one", [3] = "three"})").get<sol::table>();
    EXPECT_EQ(lua::detail::luaTableToJson(hole), nlohmann::json::parse(R"JSON({"1":"one","3":"three"})JSON"));
    EXPECT_EQ(lua::detail::luaTableToJson(lua.create_table()), nlohmann::json::array());

    auto frozen = lua.create_table();
    frozen[1] = "first";
    frozen[2] = lua::detail::FrozenJson{.value = nlohmann::json::parse(R"JSON({"kept":[1]})JSON"), .id = 1};
    frozen[3] = 3;
    EXPECT_EQ(lua::detail::luaTableToJson(frozen), nlohmann::json::parse(R"JSON(["first",{"kept":[1]},3])JSON"));

    auto const object = lua.script(R"(return {pi = 1.5, count = 2, active = true, nested = {3.25}})").get<sol::table>();
    auto const expected = nlohmann::json::parse(R"JSON({"pi":1.5,"count":2,"active":true,"nested":[3.25]})JSON");
    EXPECT_EQ(lua::detail::luaTableToJson(object), expected);
    nlohmann::json cached = {{"stale", 7}};
    std::unordered_map<std::string, std::uint64_t> frozenIds;
    lua::detail::updateCachedJson(object, cached, frozenIds);
    EXPECT_EQ(cached, expected);
}

TEST(LuaConversionTest, CopiesPlainTablesAcrossLuaStatesAndRejectsFunctions)
{
    sol::state source;
    sol::state destination;
    source.open_libraries(sol::lib::base);
    destination.open_libraries(sol::lib::base);
    auto const original =
        source.script(R"(return {name = "alpha", count = 2, ratio = 1.5, child = {true, "ok"}})").get<sol::table>();
    auto const plain = lua::detail::toPlain(original);
    ASSERT_TRUE(plain.has_value()) << plain.error();
    auto const copied = lua::detail::fromPlain(sol::state_view(destination.lua_state()), *plain).as<sol::table>();
    EXPECT_EQ(lua::detail::luaTableToJson(copied), lua::detail::luaTableToJson(original));

    auto const unsupported = source.script(R"(return function() end)").get<sol::object>();
    auto const invalid = lua::detail::toPlain(unsupported);
    ASSERT_FALSE(invalid.has_value());
    EXPECT_NE(invalid.error().find("function"), std::string::npos);
}

TEST(LuaConversionTest, LimitsPlainTableDepth)
{
    sol::state lua;
    lua.open_libraries(sol::lib::base);
    auto const chain = [&](int count) {
        lua["depth"] = count;
        return lua.script(R"(local t = true; for i = 1, depth do t = {child = t} end; return t)").get<sol::object>();
    };
    EXPECT_TRUE(lua::detail::toPlain(chain(64)).has_value());
    auto const tooDeep = lua::detail::toPlain(chain(65));
    ASSERT_FALSE(tooDeep.has_value());
    EXPECT_NE(tooDeep.error().find("nests deeper than 64"), std::string::npos);

    auto const cyclic = lua.script(R"(local t = {}; t.self = t; return t)").get<sol::table>();
    auto const cycle = lua::detail::toPlain(cyclic);
    ASSERT_FALSE(cycle.has_value());
    EXPECT_NE(cycle.error().find("nests deeper than 64"), std::string::npos);
}

TEST(ScopeLookupTest, DeclarationsPrecedeDirectivesAcrossFilesAndAliasChainsContinue)
{
    std::vector<Context::ScopeBinding> const bindings{
        {.name = "",
         .target = "other",
         .location = {.file = "x.cpp", .start = {.byte = 1}},
         .namespaceDirective = true},
        {.name = "selected", .target = "api::selected", .location = {.file = "api.hpp"}},
        {.name = "a1", .target = "a2", .location = {.file = "x.cpp", .start = {.byte = 4}}, .namespaceAlias = true},
        {.name = "a2", .target = "a3", .location = {.file = "x.cpp", .start = {.byte = 3}}, .namespaceAlias = true},
        {.name = "a3", .target = "api", .location = {.file = "x.cpp", .start = {.byte = 2}}, .namespaceAlias = true},
    };
    scope_lookup::ScopeLookup const lookup(bindings);
    auto const exists = [](std::string const& name) {
        return name == "::api::selected" || name == "::other::selected" || name == "::api::Widget";
    };
    auto const selected =
        lookup.resolve(scope_lookup::WrittenName{"selected"}, ScopeName{""}, {.file = "x.cpp", .byte = 100}, exists);
    ASSERT_TRUE(selected.name.has_value());
    EXPECT_EQ(*selected.name, "::api::selected");

    EXPECT_FALSE(
        lookup.resolve(scope_lookup::WrittenName{"a1::Widget"}, ScopeName{""}, {.file = "x.cpp", .byte = 3}, exists)
            .name.has_value()
    );
    auto const widget =
        lookup.resolve(scope_lookup::WrittenName{"a1::Widget"}, ScopeName{""}, {.file = "x.cpp", .byte = 100}, exists);
    ASSERT_TRUE(widget.name.has_value());
    EXPECT_EQ(*widget.name, "::api::Widget");
}

TEST(ScopeLookupTest, RepeatedDirectivesApplyOncePerTier)
{
    auto const directive = [](std::string file, std::size_t byte) {
        return Context::ScopeBinding{
            .target = "api",
            .location = {.file = std::move(file), .start = {.byte = byte}},
            .namespaceDirective = true,
        };
    };

    std::vector<Context::ScopeBinding> const bindings{
        directive("x.cpp", 50), directive("x.cpp", 10), directive("y.cpp", 10), directive("x.cpp", 30)
    };

    scope_lookup::ScopeLookup const lookup(bindings);
    std::vector<std::vector<std::string>> const none;
    std::vector<std::vector<std::string>> const once{{"::api::read"}};
    auto const expand = [&](std::string const& file, std::size_t byte) {
        return lookup.expand(scope_lookup::WrittenName{"read"}, ScopeName{""}, {.file = file, .byte = byte});
    };

    // The first directive in x.cpp by context order is not the first by position.
    EXPECT_EQ(expand("x.cpp", 5)[0].directives, none);
    EXPECT_EQ(expand("x.cpp", 5)[1].directives, once);
    EXPECT_EQ(expand("x.cpp", 20)[0].directives, once);
    EXPECT_EQ(expand("x.cpp", 20)[1].directives, once);
    EXPECT_EQ(expand("z.cpp", 0)[0].directives, none);
    EXPECT_EQ(expand("z.cpp", 0)[1].directives, once);

    std::vector<Context::ScopeBinding> const single{directive("x.cpp", 10), directive("x.cpp", 30)};
    scope_lookup::ScopeLookup const oneFile(single);
    auto const later = oneFile.expand(scope_lookup::WrittenName{"read"}, ScopeName{""}, {.file = "x.cpp", .byte = 5});
    EXPECT_EQ(later[0].directives, none);
    EXPECT_EQ(later[1].directives, none);
}

TEST(ScopeLookupTest, RepeatedDirectivesFollowTheAliasesOfTheirOwnFile)
{
    // Both files write `namespace outer { namespace ns = ...; } using namespace outer;` with different targets.
    std::vector<Context::ScopeBinding> bindings;
    for (auto const& [file, target] : {std::pair{"x.cpp", "::a"}, std::pair{"y.cpp", "::b"}}) {
        bindings.push_back(
            {.scope = "::outer",
             .name = "ns",
             .target = target,
             .location = {.file = file, .start = {.byte = 1}},
             .namespaceAlias = true}
        );
        bindings.push_back(
            {.target = "outer", .location = {.file = file, .start = {.byte = 2}}, .namespaceDirective = true}
        );
    }

    scope_lookup::ScopeLookup const lookup(bindings);
    auto const exists = [](std::string const& name) { return name == "::a::Widget" || name == "::b::Widget"; };
    auto const resolve = [&](std::string const& file) {
        return lookup.resolve(scope_lookup::WrittenName{"ns::Widget"}, ScopeName{""}, {.file = file, .byte = 9}, exists)
            .name.value_or("<none>");
    };

    EXPECT_EQ(resolve("x.cpp"), "::a::Widget");
    EXPECT_EQ(resolve("y.cpp"), "::b::Widget");
}

TEST(ScopeLookupTest, KeepsOnlyKnownNamesUntilTheCacheIsCleared)
{
    std::vector<Context::ScopeBinding> const bindings{
        {.target = "api", .location = {.file = "x.cpp"}, .namespaceDirective = true},
        {.target = "other", .location = {.file = "x.cpp"}, .namespaceDirective = true},
    };

    std::unordered_set<std::string> known{"::api::read"};

    auto const isKnown = [&known](std::string const& name) { return known.contains(name); };
    scope_lookup::ScopeLookup lookup(bindings, isKnown);
    auto const directives = [&] {
        return lookup.expand(scope_lookup::WrittenName{"read"}, ScopeName{""}, {.file = "x.cpp"})[0].directives;
    };

    std::vector<std::vector<std::string>> const first{{"::api::read"}};
    std::vector<std::vector<std::string>> const both{{"::api::read"}, {"::other::read"}};

    EXPECT_EQ(directives(), first);

    known.insert("::other::read");
    EXPECT_EQ(directives(), first);

    lookup.clearCache();
    EXPECT_EQ(directives(), both);
    EXPECT_TRUE(lookup.resolve(scope_lookup::WrittenName{"read"}, ScopeName{""}, {.file = "x.cpp"}, isKnown).ambiguous);
}

TEST(ScopeLookupTest, DirectivesExtendTheNamespaceThatHoldsThem)
{
    // `namespace a { using namespace b; }` makes `b::read` available as `a::read`.
    std::vector<Context::ScopeBinding> const bindings{
        {.scope = "::a", .target = "::b", .location = {.file = "x.cpp"}, .namespaceDirective = true},
    };
    scope_lookup::ScopeLookup const lookup(bindings);
    auto const directives = [&](std::string const& name, std::string const& scope) {
        return lookup.expand(scope_lookup::WrittenName{name}, ScopeName{scope}, {.file = "x.cpp"})[0].directives;
    };

    std::vector<std::vector<std::string>> const none;
    std::vector<std::vector<std::string>> const found{{"::b::read"}};

    EXPECT_EQ(directives("a::read", ""), found);
    EXPECT_EQ(directives("::a::read", ""), found);
    EXPECT_EQ(directives("read", "::a"), found);
    EXPECT_EQ(directives("read", ""), none);
    EXPECT_EQ(directives("::c::read", "::a"), none);
}

TEST(ScopeLookupTest, InlineNamespacesExposeTheirMembers)
{
    // `namespace api { inline namespace v1 { ... } }`
    std::vector<Context::ScopeBinding> const bindings{
        {.scope = "::api", .name = "v1", .target = "::api::v1", .location = {.file = "x.cpp"}, .inlineNamespace = true},
    };
    scope_lookup::ScopeLookup const lookup(bindings);
    auto const declarations = [&](std::string const& name, std::string const& scope) {
        return lookup.expand(scope_lookup::WrittenName{name}, ScopeName{scope}, {.file = "x.cpp"})[0].declarations;
    };

    std::vector<std::vector<std::string>> const none;
    std::vector<std::vector<std::string>> const found{{"::api::v1::Widget"}};

    EXPECT_EQ(declarations("api::Widget", ""), found);
    EXPECT_EQ(declarations("::api::Widget", ""), found);
    EXPECT_EQ(declarations("Widget", "::api"), found);
    EXPECT_EQ(declarations("Widget", ""), none);
    EXPECT_EQ(declarations("api::v1::Widget", ""), none);
}

TEST(ScopeLookupTest, RepeatedDirectivesSeeOnlyEarlierAliases)
{
    // The alias `outer::ns` is written between two repetitions of `using namespace outer;`.
    auto const directive = [](std::size_t byte) {
        return Context::ScopeBinding{
            .target = "outer",
            .location = {.file = "x.cpp", .start = {.byte = byte}},
            .namespaceDirective = true,
        };
    };
    std::vector<Context::ScopeBinding> const bindings{
        directive(10),
        {.scope = "::outer",
         .name = "ns",
         .target = "::a",
         .location = {.file = "x.cpp", .start = {.byte = 20}},
         .namespaceAlias = true},
        directive(30),
    };

    auto const exists = [](std::string const& name) { return name == "::a::Widget"; };
    scope_lookup::ScopeLookup const lookup(bindings, exists);
    auto const resolve = [&](std::size_t byte) {
        return lookup
            .resolve(scope_lookup::WrittenName{"ns::Widget"}, ScopeName{""}, {.file = "x.cpp", .byte = byte}, exists)
            .name;
    };

    EXPECT_EQ(resolve(25), std::nullopt);
    EXPECT_EQ(resolve(35), "::a::Widget");
}

TEST(SymbolResolverTest, FailedLookupsDoNotRetryEveryRepeatedDirective)
{
    // `read` exists, but none of the directives reaches it. Trying each repetition at every level would take
    // 200^4 lookups.
    std::string source = "namespace hidden { void read(); } namespace a { void f(); } namespace b { void g(); }\n";
    for (auto const index : std::views::iota(0, 100))
        source += std::format("using namespace a; using namespace b; void user{}();\n", index);

    auto context = parse::extractContext(SourceText{source}, "probe.cpp").value();
    auto const index = symbol_resolution::buildTargetIndex(context, true, {});
    auto const resolution = [&](std::string const& target) {
        return symbol_resolution::findSymbol(
                   index, symbol_resolution::SymbolSelector{target}, ScopeName{""}, SourceFile{"probe.cpp"}
        )
            .resolution;
    };

    ASSERT_EQ(index.scopes.distinctDirectives.size(), 2);
    ASSERT_EQ(index.scopes.directiveGroups.size(), 2);
    EXPECT_EQ(index.scopes.directiveGroups[0].size(), 100);
    EXPECT_EQ(index.scopes.directiveGroups[1].size(), 100);
    EXPECT_EQ(resolution("read()"), symbol_resolution::Resolution::Missing);
    EXPECT_EQ(resolution("absent()"), symbol_resolution::Resolution::Missing);
    EXPECT_EQ(resolution("f()"), symbol_resolution::Resolution::Found);
    EXPECT_EQ(resolution("g"), symbol_resolution::Resolution::Found);
}

TEST(SymbolResolverTest, FailedLookupsDoNotCombineDistinctDirectives)
{
    // Every directive can put its namespace in front of a name, so trying all combinations takes 300^4 lookups.
    std::string source = "namespace hidden { void read(); }\n";
    source.append_range(
        std::views::iota(0uz, 300uz)
        | std::views::transform([](std::size_t index) {
              return std::format("namespace n{0} {{ void f{0}(); }} using namespace n{0};\n", index);
          })
        | std::views::join
    );
    source += "namespace outer { namespace inner { void deep(); } using namespace inner; } namespace o = outer;\n";
    source += "namespace user { using namespace o; }\n";
    auto context = parse::extractContext(SourceText{source}, "probe.cpp").value();
    auto const index = symbol_resolution::buildTargetIndex(context, true, {});
    auto const resolution = [&](std::string const& target, std::string const& scope) {
        return symbol_resolution::findSymbol(
                   index, symbol_resolution::SymbolSelector{target}, ScopeName{scope}, SourceFile{"probe.cpp"}
        )
            .resolution;
    };

    EXPECT_EQ(resolution("read", ""), symbol_resolution::Resolution::Missing);
    EXPECT_EQ(resolution("n7::read", ""), symbol_resolution::Resolution::Missing);
    EXPECT_EQ(resolution("f299", ""), symbol_resolution::Resolution::Found);

    // Reached by replacing an alias, then a directive's namespace, and by a directive that names the alias.
    EXPECT_EQ(resolution("o::deep", ""), symbol_resolution::Resolution::Found);
    EXPECT_EQ(resolution("outer::deep", ""), symbol_resolution::Resolution::Found);
    EXPECT_EQ(resolution("deep", "::user"), symbol_resolution::Resolution::Found);
    EXPECT_EQ(resolution("user::deep", ""), symbol_resolution::Resolution::Found);
}

TEST(SymbolResolverTest, FailedLookupsDoNotStackNamespacesThatHoldDirectives)
{
    // `read` exists out of reach, and every namespace put in front of it is one whose directive could replace it.
    std::string source = "namespace hidden { void read(); }\n";
    source.append_range(
        std::views::iota(0uz, 100uz)
        | std::views::transform([](std::size_t index) {
              return std::format(
                  "namespace n{0} {{ void f{0}(); }} namespace n{0} {{ using namespace n{1}; }} using namespace "
                  "n{0};\n",
                  index,
                  (index + 1) % 100
              );
          })
        | std::views::join
    );
    auto context = parse::extractContext(SourceText{source}, "probe.cpp").value();
    auto const index = symbol_resolution::buildTargetIndex(context, true, {});
    auto const resolution = [&](std::string const& target) {
        return symbol_resolution::findSymbol(
                   index, symbol_resolution::SymbolSelector{target}, ScopeName{""}, SourceFile{"probe.cpp"}
        )
            .resolution;
    };

    EXPECT_EQ(resolution("read"), symbol_resolution::Resolution::Missing);
    EXPECT_EQ(resolution("n7::read"), symbol_resolution::Resolution::Missing);
    EXPECT_EQ(resolution("f42"), symbol_resolution::Resolution::Found);
    EXPECT_EQ(resolution("n41::f42"), symbol_resolution::Resolution::Found);
}

TEST(SymbolResolverTest, RepeatedDirectivesFollowTheAliasesOfTheirOwnFile)
{
    auto context = parse::extractContext(
                       SourceText{"namespace a { void read(); void only(); } namespace b { void read(); }"}, "api.hpp"
    )
                       .value();
    auto const include = [&](std::string const& text, std::string const& file) {
        auto const other = parse::extractContext(SourceText{text}, file).value();
        context.scopeBindings.append_range(other.scopeBindings);
    };
    include("namespace chosen = a;\nusing namespace chosen;", "first.cpp");
    include("namespace chosen = b;\nusing namespace chosen;", "second.cpp");
    auto const index = symbol_resolution::buildTargetIndex(context, true, {});
    ASSERT_EQ(index.scopes.distinctDirectives.size(), 1);

    using symbol_resolution::Resolution;
    auto const find = [&](std::string const& target, std::string const& file) {
        return symbol_resolution::findSymbol(
            index, symbol_resolution::SymbolSelector{target}, ScopeName{""}, SourceFile{file}
        );
    };
    auto const first = find("read", "first.cpp");
    auto const second = find("read", "second.cpp");
    ASSERT_EQ(first.resolution, Resolution::Found);
    ASSERT_EQ(second.resolution, Resolution::Found);
    EXPECT_EQ(first.candidate->identityKey, "::a::read()");
    EXPECT_EQ(second.candidate->identityKey, "::b::read()");

    // Elsewhere, both files' directives count, and each still follows its own alias.
    EXPECT_EQ(find("read", "third.cpp").resolution, Resolution::Ambiguous);
    EXPECT_EQ(find("only", "third.cpp").resolution, Resolution::Found);
}

TEST(NodeKeyTest, DistinguishesTreesAndFindsTheSameNodeAgain)
{
    auto const first = parse::parseCpp(SourceText{"int value;"}).value();
    auto const second = parse::parseCpp(SourceText{"int value;"}).value();
    analysis::NodeMap<int> cache;
    cache.emplace(analysis::NodeKey(first.rootNode()), 7);

    EXPECT_EQ(cache.at(analysis::NodeKey(first.rootNode())), 7);
    EXPECT_FALSE(cache.contains(analysis::NodeKey(second.rootNode())));
}

TEST(ContextLuaTest, JsonAndLuaWritersUseSameSchema)
{
    auto const root = std::filesystem::path(__FILE__).parent_path().parent_path() / "samples/testproject";
    std::vector<SourceFile> files;
    for (auto const& path : {
             root / "include/sample.hpp",
             root / "include/showcase.hpp",
             root / "include/flow.hpp",
             root / "src/sample.cpp",
             root / "src/flow.cpp",
             root / "tour.md",
         })
        files.emplace_back(path);

    auto context = parse::processSourceFiles(files, true).value();
    inja::json json;
    to_json(json, context);
    sol::state const state;
    sol::state_view const lua(state.lua_state());
    auto const direct = lua::detail::contextToLuaDirect(lua, context).value();
    auto const legacy = lua::detail::jsonToLua(lua, json).as<sol::table>();
    EXPECT_EQ(lua::detail::luaTableToJson(direct), lua::detail::luaTableToJson(legacy));

    lua::detail::ContextSelection selection;
    selection.categories = {"functions", "variables"};
    selection.fields["functions"] = {"name", "returnType"};
    auto projected = lua::detail::contextToLuaDirect(lua, context, selection).value();
    EXPECT_EQ(projected["functions"].get<sol::table>().size(), context.functions.size());
    EXPECT_EQ(projected["variables"].get<sol::table>().size(), context.variables.size());
    EXPECT_FALSE(projected["classes"].valid());
    if (!context.functions.empty()) {
        auto first = projected["functions"].get<sol::table>()[1].get<sol::table>();
        EXPECT_EQ(first["name"].get<std::string>(), context.functions.front().name);
        EXPECT_FALSE(first["locations"].valid());
    }

    CompileTimeConstruct construct;
    construct.kind = "reflection";
    construct.source = "^^T";
    context.compileTimeConstructs.push_back(std::move(construct));
    lua::detail::ContextSelection constructSelection;
    constructSelection.categories = {"compileTimeConstructs"};
    constructSelection.fields["compileTimeConstructs"] = {"kind"};
    auto constructs = lua::detail::contextToLuaDirect(lua, context, constructSelection).value();
    auto firstConstruct = constructs["compileTimeConstructs"].get<sol::table>()[1].get<sol::table>();
    EXPECT_EQ(firstConstruct["kind"].get<std::string>(), "reflection");
    EXPECT_FALSE(firstConstruct["source"].valid());
}

TEST(SyntaxTest, BooleanImplicationRespectsShortCircuitStructure)
{
    std::string const source = "void f() { if (a && b) use(); if (a || b) use(); }";
    auto const tree = parse::parseCpp(SourceText{source}).value();
    auto const find = [&](auto&& self, ts::Node node, std::string_view wanted) -> std::optional<ts::Node> {
        if (analysis::syntax::text(node, source) == wanted)
            return node;

        for (auto const& child : ts::views::namedChildren(node)) {
            if (auto found = self(self, child, wanted))
                return found;
        }

        return std::nullopt;
    };
    auto const conjunction = find(find, tree.rootNode(), "a && b");
    auto const disjunction = find(find, tree.rootNode(), "a || b");
    ASSERT_TRUE(conjunction);
    ASSERT_TRUE(disjunction);
    auto const atom = [&](ts::Node const& node, bool truth) -> std::optional<std::string> {
        if (analysis::syntax::text(node, source) == "a" && truth)
            return "a true";

        if (analysis::syntax::text(node, source) == "a" && !truth)
            return "a false";

        return std::nullopt;
    };
    EXPECT_EQ(analysis::syntax::impliesWhen(*conjunction, true, source, atom), "a true");
    EXPECT_FALSE(analysis::syntax::impliesWhen(*conjunction, false, source, atom));
    EXPECT_FALSE(analysis::syntax::impliesWhen(*disjunction, true, source, atom));
    EXPECT_EQ(analysis::syntax::impliesWhen(*disjunction, false, source, atom), "a false");
}

/**
 * @brief The outermost named node whose text is exactly @p wanted.
 */
std::optional<ts::Node>
findByText(ts::Node node, std::string_view source, std::string_view wanted)
{
    if (analysis::syntax::text(node, source) == wanted)
        return node;

    for (auto const& child : ts::views::namedChildren(node)) {
        if (auto found = findByText(child, source, wanted))
            return found;
    }

    return std::nullopt;
}

TEST(SyntaxTest, KeysIgnoreCommentsWhitespaceParenthesesAndThis)
{
    std::string const source =
        "void f() {\n"
        "    use(this->value // line\n"
        "        ->next);\n"
        "    use(this -> value /* block */ . other);\n"
        "    use(((*this).x));\n"
        "    use(a / b);\n"
        "    use(a/* c */*b);\n"
        "}\n";
    auto const tree = parse::parseCpp(SourceText{source}).value();
    for (auto const& [expression, key] : std::vector<std::pair<std::string_view, std::string_view>>{
             {"this->value // line\n        ->next", "value->next"},
             {"this -> value /* block */ . other", "value.other"},
             {"((*this).x)", "x"},
             {"a / b", "a/b"},
             {"a/* c */*b", "a*b"},
         }) {
        auto const node = findByText(tree.rootNode(), source, expression);
        ASSERT_TRUE(node.has_value()) << expression;
        EXPECT_EQ(analysis::syntax::key(*node, source), key) << expression;
    }
}

TEST(SyntaxTest, SpellsOperatorsWithoutSurroundingWhitespace)
{
    std::string const source = "void f() { use(a  +\n b); use(p  ->  q); use(x += 1); use(- n); use(* p); use(!c); }";
    auto const tree = parse::parseCpp(SourceText{source}).value();
    for (auto const& [expression, spelling] : std::vector<std::pair<std::string_view, std::string_view>>{
             {"a  +\n b", "+"},
             {"p  ->  q", "->"},
             {"x += 1", "+="},
             {"- n", "-"},
             {"* p", "*"},
             {"!c", "!"},
         }) {
        auto const node = findByText(tree.rootNode(), source, expression);
        ASSERT_TRUE(node.has_value()) << expression;
        EXPECT_EQ(analysis::syntax::operatorOf(*node, source), spelling) << expression;
    }
}

TEST(DiscoveryTest, FollowsIncludesAndFallsBackForMissingQuotedInclude)
{
    auto const root = std::filesystem::path(__FILE__).parent_path() / "fixtures/discovery";
    auto const names = [](std::vector<SourceFile> const& files) {
        std::vector<std::string> result;
        result.reserve(files.size());
        for (auto const& file : files)
            result.push_back(file.value_of().filename().string());

        return result;
    };
    auto const contains = [](std::vector<std::string> const& files, std::string const& name) {
        return std::ranges::find(files, name) != files.end();
    };
    auto const sparse = names(analysis::discoverIncludes({SourceFile{root / "src/target.cpp"}}, root));
    EXPECT_EQ(sparse.size(), 3);
    EXPECT_TRUE(contains(sparse, "target.cpp"));
    EXPECT_TRUE(contains(sparse, "local.hpp"));
    EXPECT_TRUE(contains(sparse, "shared.hpp"));
    EXPECT_FALSE(contains(sparse, "unrelated.cpp"));

    auto const fallback = names(analysis::discoverIncludes({SourceFile{root / "src/missing.cpp"}}, root));
    EXPECT_TRUE(contains(fallback, "unrelated.cpp"));
    EXPECT_TRUE(contains(fallback, "shared.hpp"));
}

TEST(DiscoveryTest, ReadsIncludeFlagsFromCompileDatabase)
{
    TempDirectory const temp{"vibe_discovery_compile_flags_test"};
    auto const& root = temp.root();
    for (auto const& directory : {"src", "one", "two", "three"})
        std::filesystem::create_directories(root / directory);

    auto const write = [&](std::string_view name, std::string_view contents) {
        std::ofstream stream(root / name);
        stream << contents;
    };
    write("src/main.cpp", "#include <one.hpp>\n#include <two.hpp>\n#include <three.hpp>\n");
    write("one/one.hpp", "// one\n");
    write("two/two.hpp", "// two\n");
    write("three/three.hpp", "// three\n");
    write(
        "compile_commands.json",
        std::format(
            R"([{{"directory":"{}","file":"src/main.cpp","arguments":["clang++","-I","one","-isystem","two","-Ithree","-I"]}}])",
            root.string()
        )
    );

    auto const files = analysis::discoverIncludes({SourceFile{root / "src/main.cpp"}}, root);
    std::vector<std::string> names;
    names.reserve(files.size());
    for (auto const& file : files)
        names.push_back(file.value_of().filename().string());

    EXPECT_EQ(names, (std::vector<std::string>{"one.hpp", "main.cpp", "three.hpp", "two.hpp"}));
}

TEST(CompilationDatabaseTest, ParsesCommandQuotesAndPreservesOriginalBranchLines)
{
    TempDirectory const temp{"vibe_compile_branches_test"};
    auto const& root = temp.root();
    {
        std::ofstream stream(root / "sample.cpp");
        stream << "#if defined(ON)\nint yes;\n#else\nint no;\n#endif\n"
                  "#if 0\nint never;\n#endif\n"
                  "#ifdef FROM_HEADER\nint maybe;\n#endif\n"
                  "#include <config.hpp>\n#ifdef ON\nint after_header;\n#endif\n";
    }
    {
        std::ofstream stream(root / "compile_commands.json");
        stream << std::format(
            R"([{{"directory":"{}","file":"sample.cpp","command":"clang++ -DON -I'path with spaces' -c sample.cpp"}}])",
            root.string()
        );
    }
    auto const commands = analysis::loadCompilationDatabase(root / "compile_commands.json");
    ASSERT_EQ(commands.size(), 1);
    EXPECT_EQ(commands[0].arguments[2], "-Ipath with spaces");
    auto const states = analysis::branchStates(root / "sample.cpp", commands[0]);
    ASSERT_EQ(states.size(), 15);
    EXPECT_EQ(states[1], analysis::BranchState::Active);
    EXPECT_EQ(states[3], analysis::BranchState::Inactive);
    EXPECT_EQ(states[6], analysis::BranchState::Inactive);
    EXPECT_EQ(states[9], analysis::BranchState::Unknown);
    EXPECT_EQ(states[13], analysis::BranchState::Unknown);
    auto alternate = commands[0];
    alternate.arguments[1] = "-UON";
    auto const alternateStates = analysis::branchStates(root / "sample.cpp", alternate);
    EXPECT_EQ(alternateStates[1], analysis::BranchState::Inactive);
    EXPECT_EQ(alternateStates[3], analysis::BranchState::Active);
}

TEST(BranchStatesTest, AppliesSplitCompilerFlagsAndElifBranches)
{
    using State = analysis::BranchState;
    TempDirectory const temp{"vibe_branch_flags_test"};
    auto const file = temp.root() / "branch_flags.cpp";
    {
        std::ofstream stream(file);
        stream << "#if FEATURE /* disabled */\nint first;\n"
                  "#elif OTHER // enabled\nint second;\n"
                  "#else\nint third;\n#endif\n"
                  "#ifdef REMOVED\nint fourth;\n#endif\n"
                  "#ifndef REMOVED\nint fifth;\n#endif\n";
    }

    analysis::CompileCommand const command{
        .file = file,
        .directory = file.parent_path(),
        .arguments = {"clang++", "-D", "FEATURE=0", "-DOTHER", "-U", "REMOVED"},
    };
    auto const states = analysis::branchStates(file, command);
    ASSERT_EQ(states.size(), 13);
    EXPECT_EQ(states[1], State::Inactive);
    EXPECT_EQ(states[3], State::Active);
    EXPECT_EQ(states[5], State::Inactive);
    EXPECT_EQ(states[8], State::Inactive);
    EXPECT_EQ(states[11], State::Active);
}

TEST(BranchStatesTest, TracksSourceDefinesAndForgetsUnknownBranchChanges)
{
    using State = analysis::BranchState;
    TempDirectory const temp{"vibe_branch_defines_test"};
    auto const file = temp.root() / "branch_defines.cpp";
    {
        std::ofstream stream(file);
        stream << "#define FLAG 1\n#ifdef FLAG\nint defined;\n#endif\n"
                  "#undef FLAG\n#ifndef FLAG\nint undefined;\n#endif\n"
                  "#define MAYBE 1\n#if UNKNOWN\n#undef MAYBE\n#endif\n"
                  "#ifdef MAYBE\nint uncertain;\n#endif\n";
    }

    auto const states = analysis::branchStates(file, {});
    ASSERT_EQ(states.size(), 15);
    EXPECT_EQ(states[2], State::Active);
    EXPECT_EQ(states[6], State::Active);
    EXPECT_EQ(states[13], State::Unknown);
}

TEST(BranchExpressionTest, EvaluatesKnownAndUnknownConditions)
{
    using State = analysis::BranchState;
    analysis::detail::MacroDefinitions const definitions{{"ON", "1"}, {"OFF", std::nullopt}};
    auto const evaluate = [&](std::string_view expression) {
        return analysis::detail::BranchExpression(expression, definitions).evaluate();
    };
    EXPECT_EQ(evaluate("defined(ON) && !defined(OFF)"), State::Active);
    EXPECT_EQ(evaluate("ON && OFF"), State::Inactive);
    EXPECT_EQ(evaluate("0 && MISSING"), State::Inactive);
    EXPECT_EQ(evaluate("1 || MISSING"), State::Active);
    EXPECT_EQ(evaluate("defined(MISSING)"), State::Unknown);
    EXPECT_EQ(evaluate("ON > 0"), State::Unknown);
    EXPECT_EQ(evaluate("(ON || OFF"), State::Unknown);
}

TEST(TypeParserTest, ParsesNestedTemplateTokens)
{
    analysis::detail::TypeParser parser({"std", "::", "vector", "<", "int", ">"});
    auto const result = parser.parseAll();
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->text(), "std::vector<int>");
}

// --- TypeRef ---------------------------------------------------------------------------------------

TEST(TypeRefTest, ParsesNestedTemplatesAndQualifiers)
{
    auto const type = parseType("std::map<int, std::vector<Foo<Bar>>> const&");
    ASSERT_TRUE(type.has_value());
    EXPECT_EQ(type->head(), "std::map");
    ASSERT_EQ(type->args().size(), 2);
    EXPECT_EQ(type->args()[1].head(), "std::vector");
    EXPECT_EQ(type->args()[1].args()[0].head(), "Foo");
    EXPECT_TRUE(type->isConst());
    EXPECT_EQ(type->reference, TypeRef::Reference::LValue);
    EXPECT_EQ(type->text(), "std::map<int, std::vector<Foo<Bar>>> const&");
}

TEST(TypeRefTest, ParsesConditionalAndValueArguments)
{
    auto const type = parseType("std::conditional_t<IsConst, std::optional<A> const, std::optional<B>>");
    ASSERT_TRUE(type.has_value());
    ASSERT_EQ(type->args().size(), 3);
    EXPECT_EQ(type->args()[1].head(), "std::optional");
    EXPECT_TRUE(type->args()[1].baseConst);

    auto const array = parseType("std::array<int, N * 2>");
    ASSERT_TRUE(array.has_value());
    ASSERT_EQ(array->args().size(), 2);
    EXPECT_TRUE(array->args()[1].isValue);
    EXPECT_EQ(array->args()[1].opaque, "N*2");
}

TEST(TypeRefTest, KeepsFunctionAndMemberPointerTypesOpaque)
{
    auto const function = parseType("void(int, char const*)");
    ASSERT_TRUE(function.has_value());
    EXPECT_TRUE(function->components.empty());
    EXPECT_FALSE(function->opaque.empty());

    auto const wrapped = parseType("std::function<bool(Foo const&)>");
    ASSERT_TRUE(wrapped.has_value());
    ASSERT_EQ(wrapped->args().size(), 1);
    EXPECT_FALSE(wrapped->args()[0].opaque.empty());

    auto const member = parseType("int Foo::*");
    ASSERT_TRUE(member.has_value());
    EXPECT_TRUE(member->components.empty());
    EXPECT_EQ(member->opaque, "int Foo::*");
}

TEST(TypeRefTest, ParsesPointersBuiltinsAndPlaceholders)
{
    auto const pointer = parseType("char const* const*");
    ASSERT_TRUE(pointer.has_value());
    EXPECT_TRUE(pointer->baseConst);
    ASSERT_EQ(pointer->pointers.size(), 2);
    EXPECT_TRUE(pointer->pointers[0]);
    EXPECT_FALSE(pointer->pointers[1]);

    auto const builtin = parseType("unsigned long long");
    ASSERT_TRUE(builtin.has_value());
    EXPECT_EQ(builtin->head(), "unsigned long long");

    auto const autoReference = parseType("auto const&");
    auto const decltypeAuto = parseType("decltype(auto)");
    auto const pack = parseType("Args&&...");
    ASSERT_TRUE(autoReference && decltypeAuto && pack);
    EXPECT_TRUE(autoReference->isAuto());
    EXPECT_TRUE(decltypeAuto->isAuto());
    EXPECT_TRUE(pack->pack);

    auto const nested = parseType("typename std::vector<T>::iterator");
    ASSERT_TRUE(nested.has_value());
    EXPECT_EQ(nested->head(), "std::vector::iterator");
    EXPECT_EQ(nested->text(), "std::vector<T>::iterator");
}

TEST(TypeRefTest, IgnoresCommentsInsideTheSpelling)
{
    auto const type = parseType("Application&\n    // NOLINTNEXTLINE(readability-make-member-function-const)");
    ASSERT_TRUE(type.has_value());
    EXPECT_EQ(type->text(), "Application&");
}

TEST(TypeRefTest, SubstitutesPlaceholdersAndParameters)
{
    auto const constInt = parseType("int const");
    auto const string = parseType("std::string");
    auto const reference = parseType("$1&");
    auto const optional = parseType("std::optional<T>");
    auto const sizeType = parseType("T::size_type");
    ASSERT_TRUE(constInt && string && reference && optional && sizeType);

    auto const bindings = std::unordered_map<std::string, TypeRef>{
        {"$1", *constInt},
        {"T", *string},
    };
    EXPECT_EQ(analysis::substitute(*reference, bindings).text(), "int const&");
    EXPECT_EQ(analysis::substitute(*optional, bindings).text(), "std::optional<std::string>");
    EXPECT_EQ(analysis::substitute(*sizeType, bindings).text(), "std::string::size_type");
}

TEST(TypeRefTest, ReadsEdgeCaseSpellings)
{
    auto const text = [](std::string_view spelling) -> std::string {
        auto const type = parseType(spelling);
        if (not type.has_value())
            return "<none>";

        return type->opaque.empty() ? type->text() : "opaque " + type->opaque;
    };
    for (auto const& [spelling, expected] : std::vector<std::pair<std::string_view, std::string_view>>{
             {"Foo /* a */ const /* b */ &", "Foo const&"},
             {"Foo // x\n *", "Foo*"},
             {"Foo /* never closed", "Foo"},
             {"Foo // tail", "Foo"},
             {"struct Foo", "Foo"},
             {"struct", "<none>"},
             {"Foo::", "<none>"},
             {"int Foo::Bar::* const", "opaque int Foo::Bar::*const"},
             {"Foo<>", "Foo<>"},
             {"Foo<int", "<none>"},
             {"Foo<f(a, b), (1 > 0)>", "Foo<f(a,b), (1>0)>"},
             {"Foo<N + Bar<1>::v>", "Foo<N+Bar<1>::v>"},
             {"Foo<int>, Bar", "<none>"},
             {"/*/ junk */ int", "int"},
             {"T::template rebind<U>::other", "T::rebind<U>::other"},
             {"vector<", "<none>"},
             {"int(", "opaque int("},
             {"int @", "<none>"},
             {"int ... x", "<none>"},
         }) {
        EXPECT_EQ(text(spelling), expected) << spelling;
    }

    auto const callback = parseType("Foo<int(*)(int), x>");
    ASSERT_TRUE(callback.has_value());
    ASSERT_EQ(callback->args().size(), 2);
    EXPECT_EQ(callback->args()[0].opaque, "int(*)(int)");
    EXPECT_FALSE(callback->args()[0].isValue);
}

TEST(TypeRefTest, CollapsesReferencesWhenSubstituting)
{
    auto const lvalue = parseType("int&");
    auto const rvalue = parseType("int&&");
    auto const forwarding = parseType("T&&");
    auto const reference = parseType("T&");
    ASSERT_TRUE(lvalue && rvalue && forwarding && reference);
    auto const withT = [](TypeRef const& bound) { return std::unordered_map<std::string, TypeRef>{{"T", bound}}; };
    EXPECT_EQ(analysis::substitute(*forwarding, withT(*lvalue)).text(), "int&");
    EXPECT_EQ(analysis::substitute(*reference, withT(*rvalue)).text(), "int&");
    EXPECT_EQ(analysis::substitute(*forwarding, withT(*rvalue)).text(), "int&&");
}

TEST(SymbolResolverTest, MatchesSelectorQualifiersScopesAndShortNames)
{
    auto const source = R"(
namespace api {
struct Widget {
    void run();
    void run() const;
    void vol() volatile;
    void vol();
    void var(int, ...);
    void var(int);
};
namespace inner { struct Deep {}; }
using namespace inner;
}
)";
    auto context = parse::extractContext(SourceText{source}, "probe.cpp").value();
    auto const index = symbol_resolution::buildTargetIndex(context, true, {});
    using symbol_resolution::Resolution;
    auto const found = [&](std::string const& target) {
        auto const match = symbol_resolution::findSymbol(
            index, symbol_resolution::SymbolSelector{target}, ScopeName{"::api"}, SourceFile{"probe.cpp"}
        );

        return match.resolution == Resolution::Found && match.candidate != nullptr
            ? match.candidate->identityKey
            : "<not found>";
    };
    EXPECT_EQ(found("Widget::run()"), "::api::Widget::run()");
    EXPECT_EQ(found("Widget::run() const"), "::api::Widget::run() const");
    EXPECT_EQ(found("api::Widget::vol() volatile"), "::api::Widget::vol() volatile");
    EXPECT_EQ(found("Widget::vol()"), "::api::Widget::vol()");
    EXPECT_EQ(found("Widget::var(int, ...)"), "::api::Widget::var(3, int...)");
    EXPECT_EQ(found("Widget::var(int)"), "::api::Widget::var(3, int)");

    EXPECT_EQ(
        symbol_resolution::findSymbol(
            index, symbol_resolution::SymbolSelector{"Deep"}, ScopeName{"::api::Widget"}, SourceFile{"probe.cpp"}
        )
            .resolution,
        Resolution::Found
    );
    EXPECT_EQ(
        symbol_resolution::findReferenceSymbol(
            index, symbol_resolution::SymbolSelector{"run"}, ScopeName{"::api"}, SourceFile{"probe.cpp"}
        )
            .resolution,
        Resolution::Ambiguous
    );
    EXPECT_EQ(symbol_resolution::findUniqueUnqualifiedSymbol(index, "run").resolution, Resolution::Ambiguous);
    EXPECT_EQ(symbol_resolution::findUniqueUnqualifiedSymbol(index, "api").resolution, Resolution::Found);
}

// --- Resolver --------------------------------------------------------------------------------------

/**
 * @brief Parses one source, indexes its declarations, and resolves expressions found by their text.
 */
class ResolverTest : public ::testing::Test {
protected:
    void
    load(std::string source, bool nameFallback = false)
    {
        source_ = std::move(source);
        context_ = parse::extractContext(SourceText{source_}, "test.cpp").value();
        tree_ = std::make_unique<ts::Tree>(parse::parseCpp(SourceText{source_}).value());
        index_ = std::make_unique<analysis::ModelIndex>(context_);
        bindings_ = std::make_unique<scope_lookup::ScopeLookup>(context_.scopeBindings);
        normalizer_ = std::make_unique<type_identity::TypeNormalizer>(context_);
        rules_ = analysis::defaultTypeRules();
        resolver_ = std::make_unique<analysis::Resolver>(
            *index_,
            rules_,
            source_,
            tree_->rootNode(),
            analysis::NameLookup{
                .bindings = bindings_.get(),
                .normalizer = normalizer_.get(),
                .file = "test.cpp",
                .nameFallback = nameFallback,
            }
        );
    }

    /**
     * @brief The last expression node whose text is exactly @p text.
     */
    [[nodiscard]] std::optional<ts::Node>
    find(std::string_view text) const
    {
        std::optional<ts::Node> found;
        auto const visit = [&](auto const& self, ts::Node const& node) -> void {
            if (node.isNamed() && analysis::syntax::text(node, source_) == text)
                found = node;

            for (auto const& child : ts::views::namedChildren(node))
                self(self, child);
        };
        visit(visit, tree_->rootNode());

        return found;
    }

    [[nodiscard]] std::string
    typeText(std::string_view expression, bool byName = false)
    {
        auto const node = find(expression);
        if (not node.has_value())
            return "<no node>";

        auto const type = resolver_->typeOf(*node, byName);

        return type ? type->text() : "<nil>";
    }

    std::string source_;
    Context context_;
    std::unique_ptr<ts::Tree> tree_;
    std::unique_ptr<analysis::ModelIndex> index_;
    std::unique_ptr<scope_lookup::ScopeLookup> bindings_;
    std::unique_ptr<type_identity::TypeNormalizer> normalizer_;
    std::unordered_map<std::string, analysis::TypeRule> rules_;
    std::unique_ptr<analysis::Resolver> resolver_;
};

TEST_F(ResolverTest, ResolvesReferenceReturningFunctionDeclaration)
{
    load(R"(
namespace util::build { struct Version {}; Version const& getVersion(); }
void show() { util::build::getVersion(); }
)");
    auto const call = find("util::build::getVersion()");
    ASSERT_TRUE(call.has_value());
    auto const targets = resolver_->callTargets(*call);
    ASSERT_EQ(targets.candidates.size(), 1);
    EXPECT_EQ(targets.candidates.front()->name, "getVersion");
    EXPECT_EQ(typeText("util::build::getVersion()"), "::util::build::Version const&");
}

TEST_F(ResolverTest, ResolvesTypesThroughNamespaceBindings)
{
    load(R"(
namespace api { struct Widget {}; }
namespace short_api = api;
using api::Widget;
void f() { Widget direct; short_api::Widget aliased; use(direct); use(aliased); }
)");
    EXPECT_EQ(typeText("direct"), "::api::Widget");
    EXPECT_EQ(typeText("aliased"), "::api::Widget");
}

TEST_F(ResolverTest, NormalizesConcreteMemberAliasFromPrimaryTemplate)
{
    load(R"(
namespace api {
template <class T> struct Plain { using value_type = T*; };
}
void f() { api::Plain<int>::value_type value{}; use(value); }
)");
    EXPECT_EQ(typeText("value"), "int*");
}

TEST_F(ResolverTest, FindsCallsThroughBindingsAndArgumentNamespaces)
{
    load(R"(
namespace api {
    struct Widget {};
    int selected(Widget);
    int imported();
}
namespace unrelated { int missing(); }
namespace short_api = api;
using api::imported;
void f() {
    api::Widget widget;
    selected(widget);
    imported();
    short_api::imported();
    missing();
}
)");
    for (auto const name : {"selected(widget)", "imported()", "short_api::imported()"}) {
        auto const call = find(name);
        ASSERT_TRUE(call.has_value());
        EXPECT_EQ(resolver_->callTargets(*call).candidates.size(), 1) << name;
    }

    auto const missing = find("missing()");
    ASSERT_TRUE(missing.has_value());
    EXPECT_TRUE(resolver_->callTargets(*missing).candidates.empty());
    EXPECT_EQ(resolver_->callTargets(*missing, true).candidates.size(), 1);
}

TEST_F(ResolverTest, DirectCalleeDeclarationHasCallableIdentity)
{
    load(R"(
int choose(int);
void f() { choose(1); }
)");
    auto const call = find("choose(1)");
    ASSERT_TRUE(call.has_value());
    auto const targets = resolver_->callTargets(*call);
    ASSERT_EQ(targets.candidates.size(), 1);

    auto const callee = find("choose");
    ASSERT_TRUE(callee.has_value());
    auto const declaration = resolver_->declarationOf(*callee);
    ASSERT_TRUE(declaration.has_value());
    EXPECT_EQ(declaration->kind, analysis::Declaration::Kind::Function);
    EXPECT_EQ(declaration->identityKey, targets.candidates.front()->identityKey);
    EXPECT_FALSE(declaration->identityKey.empty());
}

TEST_F(ResolverTest, QualifiedAndMemberCalleesHaveCallableIdentity)
{
    load(R"(
namespace api { int pick(int); }
struct Worker { int run(); };
void f(Worker& worker) { api::pick(1); worker.run(); }
)");
    for (auto const& [expression, leaf] : std::vector<std::pair<std::string_view, std::string_view>>{
             {"api::pick(1)", "pick"}, {"worker.run()", "run"}
         }) {
        auto const call = find(expression);
        auto const identifier = find(leaf);
        ASSERT_TRUE(call && identifier);
        auto const targets = resolver_->callTargets(*call);
        ASSERT_EQ(targets.candidates.size(), 1) << expression;
        auto const declaration = resolver_->declarationOf(*identifier);
        ASSERT_TRUE(declaration.has_value());
        EXPECT_EQ(declaration->identityKey, targets.candidates.front()->identityKey);
    }
}

TEST_F(ResolverTest, FindsFieldsThroughTemplateBases)
{
    load(R"(
namespace ns {
template <class T> struct Box { T value; };
struct Derived : Box<std::optional<int>> {};
void f(Derived d) { use(d.value); }
}
)");
    EXPECT_EQ(typeText("d.value"), "std::optional<int>&");
}

TEST_F(ResolverTest, ExpandsAliasChains)
{
    load(R"(
namespace ns {
using A = std::optional<int>;
using B = A;
B get();
void f() { use(get()); }
}
)");
    auto const node = find("get()");
    ASSERT_TRUE(node.has_value());
    auto const type = resolver_->typeOf(*node);
    ASSERT_TRUE(type.has_value());
    EXPECT_EQ(type->text(), "std::optional<int>");
    ASSERT_NE(type->alias, nullptr);
    EXPECT_EQ(type->alias->text(), "B");
}

TEST_F(ResolverTest, PicksOverloadsByReceiverConstness)
{
    load(R"(
struct Store {
    std::optional<int>& slot();
    std::optional<int> const& slot() const;
    int other(int a, int b = 1);
};
void f(Store& s, Store const& c) { use(s.slot()); use(c.slot()); use(s.other(1)); }
)");
    EXPECT_EQ(typeText("s.slot()"), "std::optional<int>&");
    EXPECT_EQ(typeText("c.slot()"), "std::optional<int> const&");
    EXPECT_EQ(typeText("s.other(1)"), "int");
}

TEST_F(ResolverTest, FollowsSmartPointersContainersAndBindings)
{
    load(R"(
struct Url { std::optional<unsigned short> port; };
void f(std::shared_ptr<Url> url, std::map<int, Url> urls, std::pair<int, std::optional<int>> p) {
    use(url->port);
    auto it = urls.find(1);
    use(it->second.port);
    auto [key, value] = p;
    use(value);
    for (auto const& [id, entry] : urls) use(entry.port);
}
)");
    EXPECT_EQ(typeText("url->port"), "std::optional<unsigned short>&");
    EXPECT_EQ(typeText("it->second.port"), "std::optional<unsigned short>&");
    EXPECT_EQ(typeText("value"), "std::optional<int>&");
    EXPECT_EQ(typeText("entry.port"), "std::optional<unsigned short> const&");
}

TEST_F(ResolverTest, DeducesLambdaReturnTypes)
{
    load(R"(
void f() {
    auto make = [] { return std::optional<int>{}; };
    auto trailing = []() -> std::optional<long> { return {}; };
    use(make());
    use(trailing());
}
)");
    EXPECT_EQ(typeText("make()"), "std::optional<int>");
    EXPECT_EQ(typeText("trailing()"), "std::optional<long>");
}

TEST_F(ResolverTest, AnswersNothingForDependentAndUnknownNames)
{
    load(R"(
struct Known { int x; };
struct A { std::optional<int> port; };
struct B { std::optional<int> port; };
template <class T> void f(T t, Unknown u) { use(t.value); use(u.port); use(t.port); }
)");
    EXPECT_EQ(typeText("t.value"), "<nil>");
    EXPECT_EQ(typeText("u.port"), "<nil>");

    // Every field named `port` agrees, so a by-name answer exists and says so.
    auto const node = find("u.port");
    ASSERT_TRUE(node.has_value());
    auto const byName = resolver_->typeOf(*node, true);
    ASSERT_TRUE(byName.has_value());
    EXPECT_TRUE(byName->byName);
}

TEST_F(ResolverTest, FindsDeclarationsOfLocalsParametersAndFields)
{
    load(R"(
struct S {
    std::optional<int> member;
    void g(int param) { int local = param; use(local); use(member); }
};
)");
    auto const local = find("local");
    auto const member = find("member");
    ASSERT_TRUE(local && member);
    auto const localDeclaration = resolver_->declarationOf(*local);
    ASSERT_TRUE(localDeclaration.has_value());
    EXPECT_EQ(localDeclaration->kind, analysis::Declaration::Kind::Local);
    auto const field = resolver_->declarationOf(*member);
    ASSERT_TRUE(field.has_value());
    EXPECT_EQ(field->kind, analysis::Declaration::Kind::Field);
    EXPECT_EQ(field->record, "::S");
}

TEST_F(ResolverTest, ShadowingDeclaratorDeclaresRatherThanRefers)
{
    load(R"(
void f() {
    int s = 1;
    { int s = 2; use(s); }
    use(s);
}
)");
    std::vector<ts::Node> names;
    for (auto const& node : ts::views::descendants(tree_->rootNode())) {
        if (node.type() == "identifier" && analysis::syntax::text(node, source_) == "s")
            names.push_back(node);
    }

    ASSERT_EQ(names.size(), 4);
    auto const outer = names[0];
    auto const inner = names[1];
    EXPECT_TRUE(analysis::syntax::isDeclaredName(outer));
    EXPECT_TRUE(analysis::syntax::isDeclaredName(inner));
    EXPECT_FALSE(analysis::syntax::isDeclaredName(names[2]));

    // The inner declarator is inside the outer variable's scope, but it names the new variable.
    EXPECT_FALSE(resolver_->declarationOf(inner).has_value());
    auto const innerUse = resolver_->declarationOf(names[2]);
    auto const outerUse = resolver_->declarationOf(names[3]);
    ASSERT_TRUE(innerUse && outerUse && innerUse->node && outerUse->node);
    EXPECT_NE(innerUse->node->startByte(), outerUse->node->startByte());
}

TEST_F(ResolverTest, QualifiedNamesNeverReferToLocals)
{
    load(R"(
namespace keys { int result = 0; }
void f() {
    int result = 1;
    use(keys::result);
    use(result);
}
)");
    std::vector<ts::Node> names;
    for (auto const& node : ts::views::descendants(tree_->rootNode())) {
        if (node.type() == "identifier" && analysis::syntax::text(node, source_) == "result")
            names.push_back(node);
    }

    ASSERT_EQ(names.size(), 4);

    // `keys::result` names the namespace variable even inside a function with a local `result`.
    auto const qualified = resolver_->declarationOf(names[2]);
    EXPECT_TRUE(!qualified.has_value() || qualified->kind != analysis::Declaration::Kind::Local);
    auto const local = resolver_->declarationOf(names[3]);
    ASSERT_TRUE(local.has_value());
    EXPECT_EQ(local->kind, analysis::Declaration::Kind::Local);
}

TEST_F(ResolverTest, FollowsUserDefinedOperatorsAndIteration)
{
    load(R"(
struct Item { int weight; };
struct Handle { Item& operator*() const; Item* operator->() const; };
struct Table { Item& operator[](int); };
struct Cursor { Item& operator*() const; };
struct Bag { Cursor begin(); Cursor end(); };
void f(Handle h, Table t, Bag bag, Item* raw) {
    use(*h);
    use(h->weight);
    use(t[0]);
    use(raw[1]);
    for (auto& item : bag) use(item);
}
)");
    EXPECT_EQ(typeText("*h"), "::Item&");
    EXPECT_EQ(typeText("h->weight"), "int&");
    EXPECT_EQ(typeText("t[0]"), "::Item&");
    EXPECT_EQ(typeText("raw[1]"), "::Item&");
    EXPECT_EQ(typeText("item"), "::Item&");
}

TEST_F(ResolverTest, TypesExpressionForms)
{
    load(R"(
struct Point { int x; };
struct Shape {
    int area() const { use(this); return 0; }
};
void f(Point a, Point b, bool c, long n) {
    use(c ? a : b);
    use(c ? a : n);
    use((double)n);
    use(new Point{});
    use(&a);
    use(a = b);
    auto last = (n, c);
    use(n++);
    use(-n);
    use(!c);
    use(n == 1);
    use("text");
    use('t');
    use(true);
    use(nullptr);
    use(1.5);
    use(0x1F);
}
)");
    EXPECT_EQ(typeText("c ? a : b"), "::Point");
    EXPECT_EQ(typeText("c ? a : n"), "<nil>");
    EXPECT_EQ(typeText("(double)n"), "double");
    EXPECT_EQ(typeText("new Point{}"), "::Point*");
    EXPECT_EQ(typeText("&a"), "::Point*");
    EXPECT_EQ(typeText("a = b"), "::Point");
    EXPECT_EQ(typeText("n, c"), "bool");
    EXPECT_EQ(typeText("n++"), "long");
    EXPECT_EQ(typeText("-n"), "long");
    EXPECT_EQ(typeText("!c"), "bool");
    EXPECT_EQ(typeText("n == 1"), "bool");
    EXPECT_EQ(typeText("\"text\""), "char const*");
    EXPECT_EQ(typeText("'t'"), "char");
    EXPECT_EQ(typeText("true"), "bool");
    EXPECT_EQ(typeText("nullptr"), "std::nullptr_t");
    EXPECT_EQ(typeText("1.5"), "double");
    EXPECT_EQ(typeText("0x1F"), "int");
    EXPECT_EQ(typeText("this"), "::Shape const*");
}

TEST_F(ResolverTest, TypesStandardHelperCalls)
{
    load(R"(
struct Point { int x; };
void f(Point p, int n, std::pair<int, Point> pair, std::tuple<int, long> tuple) {
    use(std::move(p));
    use(std::as_const(n));
    use(static_cast<long>(n));
    use(std::make_optional(n));
    use(std::make_optional<long>(n));
    use(std::make_shared<Point>());
    use(std::make_unique<Point>());
    use(std::ref(p));
    use(std::cref(n));
    use(std::make_pair(n, p));
    use(std::get<1>(pair));
    use(std::get<long>(tuple));
    use(std::get<5>(tuple));
    use(std::addressof(p));
}
)");
    EXPECT_EQ(typeText("std::move(p)"), "::Point");
    EXPECT_EQ(typeText("std::as_const(n)"), "int");
    EXPECT_EQ(typeText("static_cast<long>(n)"), "long");
    EXPECT_EQ(typeText("std::make_optional(n)"), "std::optional<int>");
    EXPECT_EQ(typeText("std::make_optional<long>(n)"), "std::optional<long>");
    EXPECT_EQ(typeText("std::make_shared<Point>()"), "std::shared_ptr<::Point>");
    EXPECT_EQ(typeText("std::make_unique<Point>()"), "std::unique_ptr<::Point>");
    EXPECT_EQ(typeText("std::ref(p)"), "std::reference_wrapper<::Point>");
    EXPECT_EQ(typeText("std::cref(n)"), "std::reference_wrapper<int const>");
    EXPECT_EQ(typeText("std::make_pair(n, p)"), "std::pair<int, ::Point>");
    EXPECT_EQ(typeText("std::get<1>(pair)"), "::Point&");
    EXPECT_EQ(typeText("std::get<long>(tuple)"), "long");
    EXPECT_EQ(typeText("std::get<5>(tuple)"), "<nil>");
    EXPECT_EQ(typeText("std::addressof(p)"), "::Point*");
}

TEST_F(ResolverTest, TypesQualifiedNamesAndUnknownReceiversByName)
{
    load(R"(
namespace config { long limit = 0; }
namespace cfg = config;
enum class Color { red, green };
struct A { std::optional<int> port; };
struct B { std::optional<int> port; };
void f(Unknown u) {
    use(config::limit);
    use(cfg::limit);
    use(Color::red);
    use(u.port);
    use(port);
}
)");
    EXPECT_EQ(typeText("config::limit"), "long");
    EXPECT_EQ(typeText("cfg::limit"), "long");
    EXPECT_EQ(typeText("Color::red"), "::Color");
    EXPECT_EQ(typeText("u.port"), "<nil>");
    EXPECT_EQ(typeText("u.port", true), "std::optional<int>");
    EXPECT_EQ(typeText("port"), "<nil>");
    EXPECT_EQ(typeText("port", true), "std::optional<int>");
}

TEST_F(ResolverTest, MemberBodiesSeeBaseFieldsAndOutOfLineOwners)
{
    load(R"(
namespace api {
struct Base { std::optional<int> port; };
struct Derived : Base { void g() { use(port); } };
template <class T> struct Box { std::optional<long> size; void h(); };
struct Reader { std::optional<short> mark; void read(); };
struct W {};
void helper();
}
template <class T> void api::Box<T>::h() { use(size); }
namespace sa = api;
void sa::Reader::read() { use(mark); }
void api::helper() { W w; use(w); }
)");
    EXPECT_EQ(typeText("port"), "std::optional<int>");
    EXPECT_EQ(typeText("size"), "std::optional<long>");
    EXPECT_EQ(typeText("mark"), "std::optional<short>");
    EXPECT_EQ(typeText("w"), "::api::W");
}

TEST_F(ResolverTest, ResolvesConditionalAndNestedStandardTypes)
{
    load(R"(
struct Point { int x; };
void f(
    std::conditional_t<true, Point, Point> same,
    std::conditional_t<true, int, long> differ,
    std::conditional_t<true, int> partial,
    std::map<int, Point>::iterator it,
    std::vector<Point>::const_reference ref,
    std::vector<Point>::value_type value,
    std::vector<Point> const& points
) {
    use(same);
    use(differ);
    use(partial);
    use(it->second);
    use(ref);
    use(value);
    use(points.front());
}
)");
    EXPECT_EQ(typeText("same"), "::Point");
    EXPECT_EQ(typeText("differ"), "std::conditional_t<true, int, long>");
    EXPECT_EQ(typeText("partial"), "std::conditional_t<true, int>");
    EXPECT_EQ(typeText("it->second"), "::Point");
    EXPECT_EQ(typeText("ref"), "::Point const&");
    EXPECT_EQ(typeText("value"), "::Point");
    EXPECT_EQ(typeText("points.front()"), "::Point const&");
}

TEST_F(ResolverTest, ResolvesNestedRecordThroughAliasedTemplate)
{
    load(R"(
template <class T> struct Outer { struct Inner { T v; }; };
using O = Outer<long>;
void f(O::Inner i) { use(i.v); }
)");
    EXPECT_EQ(typeText("i"), "::Outer::Inner");
}

TEST_F(ResolverTest, GuessesUniqueShortNamesWhenAsked)
{
    auto const source = R"(
namespace other { struct Widget { int v; }; using Id = long; }
namespace one { struct Twin {}; }
namespace two { struct Twin {}; }
void f() { Widget w; Id i; Twin t; other::Missing m; ::Widget g; use(w); use(i); use(t); use(m); use(g); }
)";
    load(source);
    EXPECT_EQ(typeText("w"), "Widget");
    load(source, true);
    EXPECT_EQ(typeText("w"), "::other::Widget");
    EXPECT_EQ(typeText("i"), "long");
    EXPECT_EQ(typeText("t"), "Twin");
    EXPECT_EQ(typeText("m"), "other::Missing");
    EXPECT_EQ(typeText("g"), "::Widget");
}

TEST_F(ResolverTest, MergesFieldTypesFoundByName)
{
    load(R"(
struct A { std::optional<int> port; Point* ptr; std::tuple<int> tuple; std::vector<int> mixed; };
struct B { std::optional<long> port; Point** ptr; std::tuple<int, long> tuple; std::optional<int> mixed; };
void f(Unknown u) { use(u.port); use(u.ptr); use(u.tuple); use(u.mixed); }
)");
    EXPECT_EQ(typeText("u.port", true), "std::optional<?>");
    EXPECT_EQ(typeText("u.ptr", true), "<nil>");
    EXPECT_EQ(typeText("u.tuple", true), "<nil>");
    EXPECT_EQ(typeText("u.mixed", true), "<nil>");
}

TEST_F(ResolverTest, DeducesBracedAutoFromASingleValue)
{
    load(R"(
struct Point { int x; };
void f(Point p) { auto one{p}; auto two{p, p}; use(one); use(two); }
)");
    EXPECT_EQ(typeText("one"), "::Point");
    EXPECT_EQ(typeText("two"), "<nil>");
}

TEST_F(ResolverTest, StopsBaseLookupAtTheDepthLimit)
{
    std::string source = "struct B0 { struct In {}; int field; long method(); };\n";
    for (auto const index : std::views::iota(1, 10))
        source += std::format("struct B{} : B{} {{}};\n", index, index - 1);

    source += "void h(B8 b8, B9 b9) { use(b8.field); use(b9.field); use(b8.method()); use(b9.method()); }\n";
    source += "struct B10 : B9 { void g() { In x; use(x); use(method()); use(field); } };\n";
    load(source);

    EXPECT_EQ(typeText("b8.field"), "int&");
    EXPECT_EQ(typeText("b9.field"), "<nil>");
    EXPECT_EQ(typeText("b9.field", true), "<nil>");
    EXPECT_EQ(typeText("b8.method()"), "long");
    EXPECT_EQ(typeText("b9.method()"), "<nil>");
    EXPECT_EQ(typeText("x"), "In");
    EXPECT_EQ(typeText("method()"), "<nil>");
    EXPECT_EQ(typeText("field"), "<nil>");

    auto const body = find("{ In x; use(x); use(method()); use(field); }");
    ASSERT_TRUE(body.has_value());
    EXPECT_EQ(
        resolver_->scopeAt(*body).lookup,
        (std::vector<std::string>{"::B10", "::B9", "::B8", "::B7", "::B6", "::B5", "::B4", "::B3", "::B2", ""})
    );
}

TEST_F(ResolverTest, StopsAliasExpansionAtTheDepthLimit)
{
    std::string source = "namespace ns { struct P {}; using A0 = P;\n";
    for (auto const index : std::views::iota(1, 9))
        source += std::format("using A{} = A{};\n", index, index - 1);

    source += "void f(A7 a7, A8 a8) { use(a7); use(a8); } }";
    load(source);

    EXPECT_EQ(typeText("a7"), "::ns::P");
    EXPECT_EQ(typeText("a8"), "P");
}

TEST_F(ResolverTest, FindsNestedTypesOfBasesInMemberBodies)
{
    load(R"(
namespace ns {
struct Base { struct Inner { int v; }; };
struct Mid : Base {};
struct Derived : Mid { void f() { Inner i; use(i); use(i.v); } };
}
)");
    EXPECT_EQ(typeText("i"), "::ns::Base::Inner");
    EXPECT_EQ(typeText("i.v"), "int&");
}

TEST_F(ResolverTest, ScopesAFunctionAfterARecordToItsNamespace)
{
    load("namespace ns { struct P {}; template <class T> struct W {}; void f() { use(1); } }");
    auto const body = find("{ use(1); }");
    ASSERT_TRUE(body.has_value());
    EXPECT_EQ(resolver_->scopeAt(*body).name, "::ns");

    load("namespace ns { struct Q {}; struct P { struct Q {}; }; auto v = Q{}; }");
    auto const initializer = find("Q{}");
    ASSERT_TRUE(initializer.has_value());
    EXPECT_EQ(resolver_->scopeAt(*initializer).name, "::ns");
    EXPECT_EQ(typeText("Q{}"), "::ns::Q");
}

TEST_F(ResolverTest, SkipsAttributesInsideDeclaredTypes)
{
    load(R"(
void f() {
    int [[maybe_unused]] const z = 1;
    std::optional<int> [[maybe_unused]] y;
    long [[a]] [[b]] w;
    const [[c]] int r = 1;
    use(z); use(y); use(w); use(r);
}
)");
    EXPECT_EQ(typeText("z"), "int const");
    EXPECT_EQ(typeText("y"), "std::optional<int>");
    EXPECT_EQ(typeText("w"), "long");
    EXPECT_EQ(typeText("r"), "int const");
}

TEST_F(ResolverTest, IgnoresOutOfRangeTupleElements)
{
    load(R"(
void f(std::pair<int, long> p, std::tuple<int> t, std::optional<int> o) {
    auto [a, b, c] = p;
    auto& [d] = t;
    use(b); use(c); use(d);
    use(std::get<1>(p)); use(std::get<2>(p)); use(std::get<0>());
    use(std::make_pair(1)); use(std::max(o));
    use(std::make_optional()); use(std::tie()); use(std::addressof());
}
)");
    EXPECT_EQ(typeText("b"), "long&");
    EXPECT_EQ(typeText("c"), "<nil>");
    EXPECT_EQ(typeText("d"), "int&");
    EXPECT_EQ(typeText("std::get<1>(p)"), "long&");
    EXPECT_EQ(typeText("std::get<2>(p)"), "<nil>");
    EXPECT_EQ(typeText("std::get<0>()"), "<nil>");
    for (auto const* call : {"std::make_pair(1)", "std::make_optional()", "std::tie()", "std::addressof()"})
        EXPECT_EQ(typeText(call), "<nil>") << call;
}

TEST_F(ResolverTest, TypesUnqualifiedMoveForwardAndAsConst)
{
    load("void f(std::optional<int> o) { use(move(o)); use(as_const(o)); use(forward(o)); }");
    EXPECT_EQ(typeText("move(o)"), "std::optional<int>");
    EXPECT_EQ(typeText("as_const(o)"), "std::optional<int>");
    EXPECT_EQ(typeText("forward(o)"), "std::optional<int>");
}

TEST_F(ResolverTest, ReportsOverloadAmbiguityAndKnownResults)
{
    load("int over(int); long over(long); int single(int); void f() { use(over(1)); use(single(1)); use(none(1)); }");
    auto const describe = [&](std::string_view text) {
        auto const node = find(text);
        if (!node.has_value())
            return std::string("<no node>");

        auto const targets = resolver_->callTargets(*node);

        return std::format("{} {} {}", targets.candidates.size(), targets.ambiguous, targets.member);
    };
    EXPECT_EQ(describe("over(1)"), "2 true false");
    EXPECT_EQ(describe("single(1)"), "1 false false");
    EXPECT_EQ(describe("none(1)"), "0 false false");

    auto const single = find("single(1)");
    ASSERT_TRUE(single.has_value());
    auto const type = resolver_->typeOf(*single, true);
    ASSERT_TRUE(type.has_value());
    EXPECT_EQ(type->text(), "int");
    EXPECT_FALSE(type->byName);
}

TEST_F(ResolverTest, BindsReceiverTemplateArgumentsInMemberCalls)
{
    load(R"(
template <class T> struct Box { T get(); T value; };
template <class T> struct Base { T base(); };
struct D : Base<long> {};
struct P {};
void f(Box<P> b, D d, Box<P>* pb) { use(b.get()); use(d.base()); use(pb->get()); use(b.value); }
)");
    EXPECT_EQ(typeText("b.get()"), "::P");
    EXPECT_EQ(typeText("d.base()"), "long");
    EXPECT_EQ(typeText("pb->get()"), "::P");
    EXPECT_EQ(typeText("b.value"), "::P&");
}

TEST_F(ResolverTest, GuessesMembersByNameOnlyForUnknownReceivers)
{
    load(R"(
struct S1 { int run(); };
struct Other { std::optional<int> missing; };
struct K { int x; };
void f(Unknown u, K k) { use(u.run()); use(k.missing); }
)");
    EXPECT_EQ(typeText("u.run()", true), "int");
    EXPECT_EQ(typeText("k.missing", true), "<nil>");
    EXPECT_EQ(typeText("u.run()"), "<nil>");
}

TEST_F(ResolverTest, TreatsQualifiedStaticCallsAsMembers)
{
    load("struct Foo { static Foo create(); }; void f() { use(Foo::create()); }");
    auto const call = find("Foo::create()");
    ASSERT_TRUE(call.has_value());
    auto const targets = resolver_->callTargets(*call);
    ASSERT_EQ(targets.candidates.size(), 1);
    EXPECT_EQ(targets.candidates.front()->name, "create");
    EXPECT_TRUE(targets.member);
    EXPECT_EQ(typeText("Foo::create()"), "::Foo");
}

TEST_F(ResolverTest, ResolvesStandardNestedTypesThroughUsingDirectives)
{
    load("using namespace std; void f() { vector<int>::value_type x; use(x); use(missing); }");
    EXPECT_EQ(typeText("x"), "int");
    EXPECT_EQ(typeText("missing"), "<nil>");
}

TEST_F(ResolverTest, NeverLooksUpBuiltinTypeNames)
{
    load("namespace ns { struct size_t {}; void f(size_t c) { use(c); } }");
    EXPECT_EQ(typeText("c"), "size_t");
}

TEST_F(ResolverTest, FollowsOnlyPointerResultsOfUserDefinedArrows)
{
    load(R"(
struct Target { int x; };
struct Proxy { Target* operator->(); };
struct Handle { Proxy operator->(); };
void f(Handle h) { use(h->x); }
)");
    EXPECT_EQ(typeText("h->x"), "<nil>");
}

// --- Flow ------------------------------------------------------------------------------------------

/**
 * @brief Builds the flow of the first function in a source and classifies statements by their text.
 */
class FlowTest : public ::testing::Test {
protected:
    void
    load(std::string source)
    {
        source_ = std::move(source);
        tree_ = std::make_unique<ts::Tree>(parse::parseCpp(SourceText{source_}).value());
        std::optional<ts::Node> function;
        for (auto const& child : ts::views::namedChildren(tree_->rootNode())) {
            if (!function && child.type() == "function_definition")
                function = child;
        }

        auto const isExit = [this](ts::Node const& call) {
            return analysis::syntax::text(call, source_).starts_with("fail(");
        };
        if (not function.has_value())
            throw std::logic_error("the source has no function definition");

        flow_ = std::make_unique<Flow>(*function, source_, isExit);
    }

    [[nodiscard]] ts::Node
    find(std::string_view text) const
    {
        std::optional<ts::Node> found;
        auto const visit = [&](auto const& self, ts::Node const& node) -> void {
            if (!found && node.isNamed() && analysis::syntax::text(node, source_) == text)
                found = node;

            for (auto const& child : ts::views::namedChildren(node))
                self(self, child);
        };
        visit(visit, tree_->rootNode());

        if (not found.has_value())
            throw std::logic_error(std::format("no node spells '{}'", text));

        return *found;
    }

    /**
     * @brief Whether `ok` holds at a node: `check();` and the true branch of `ok` set it, `reset();` clears it.
     */
    [[nodiscard]] Flow::Holds::Status
    status(std::string_view at) const
    {
        auto const classify =
            [this](ts::Node const& node, Flow::Kind, std::optional<bool> value) -> Flow::Classification {
            auto const text = analysis::syntax::text(node, source_);
            if (value.has_value())
                return {.verdict = text == "ok" && *value ? Flow::Verdict::Gen : Flow::Verdict::None, .reason = "if"};

            if (text == "check();")
                return {.verdict = Flow::Verdict::Gen, .reason = "check"};

            if (text == "reset();")
                return {.verdict = Flow::Verdict::Kill};

            return {};
        };

        return flow_->holds(find(at), classify).status;
    }

    /**
     * @brief What reaches a node when each `move(n);` gens and `reset();` kills: the gens' texts in order.
     */
    [[nodiscard]] std::pair<std::vector<std::string>, Flow::Reaching>
    reaching(std::string_view at) const
    {
        auto const classify = [this](ts::Node const& node, Flow::Kind, std::optional<bool> value) {
            auto const text = analysis::syntax::text(node, source_);
            if (value.has_value())
                return Flow::Classification{};

            if (text.starts_with("move("))
                return Flow::Classification{.verdict = Flow::Verdict::Gen, .reason = std::string(text)};

            if (text == "reset();")
                return Flow::Classification{.verdict = Flow::Verdict::Kill};

            return Flow::Classification{};
        };
        auto answer = flow_->reaching(find(at), classify, {});
        std::vector<std::string> texts;
        texts.reserve(answer.gens.size());
        for (auto const& gen : answer.gens)
            texts.push_back(gen.reason);

        std::ranges::sort(texts);

        return {texts, std::move(answer)};
    }

    std::string source_;
    std::unique_ptr<ts::Tree> tree_;
    std::unique_ptr<Flow> flow_;
};

TEST_F(FlowTest, MergesBranchesAndStopsAtExits)
{
    load(R"(
void f() {
    use(a);
    if (x) { check(); } else { check(); }
    use(b);
    if (y) { reset(); fail(1); }
    use(c);
    return;
    use(d);
}
)");
    EXPECT_EQ(status("use(a)"), Flow::Holds::Status::Entry);
    EXPECT_EQ(status("use(b)"), Flow::Holds::Status::Guarded);
    EXPECT_EQ(status("use(c)"), Flow::Holds::Status::Guarded);
    EXPECT_EQ(status("use(d)"), Flow::Holds::Status::Unreachable);
}

TEST_F(FlowTest, FollowsLoopBackEdgesAndBranchValues)
{
    load(R"(
void f() {
    check();
    while (more()) {
        use(first);
        reset();
    }
    if (ok) use(second);
    do { check(); use(third); } while (more());
}
)");
    EXPECT_EQ(status("use(first)"), Flow::Holds::Status::Unguarded);
    EXPECT_EQ(status("use(second)"), Flow::Holds::Status::Guarded);
    EXPECT_EQ(status("use(third)"), Flow::Holds::Status::Guarded);
}

TEST_F(FlowTest, AnswersStructuralQueries)
{
    load(R"(
void f() {
    start();
    if (a && b) return;
    for (int i = 0; i < 3; ++i) {
        while (c) { inner(); break; }
    }
    switch (v) { case 1: one(); break; default: other(); }
    try { risky(); } catch (...) { fail(2); }
    end();
}

)");
    auto const conditions = flow_->conditionsAt(find("inner()"));
    ASSERT_GE(conditions.size(), 2);
    EXPECT_EQ(conditions[0].kind, "while");
    EXPECT_EQ(conditions[1].kind, "for");
    EXPECT_EQ(flow_->loopsAround(find("inner()")).size(), 2);
    EXPECT_FALSE(flow_->canFallThrough(find("{ fail(2); }")));
    auto const breakingLoop = find("{ inner(); break; }").parent();
    ASSERT_TRUE(breakingLoop.has_value());
    EXPECT_TRUE(flow_->canFallThrough(*breakingLoop));

    // `start();` and `if (a && b) return;` run before `end();` on every path.
    auto const before = flow_->before(find("end();"));
    std::vector<std::string_view> texts;
    texts.reserve(before.size());
    for (auto const& node : before)
        texts.push_back(analysis::syntax::text(node, source_));

    EXPECT_NE(std::ranges::find(texts, "start();"), texts.end());
    EXPECT_NE(std::ranges::find(texts, "a && b"), texts.end());
    EXPECT_EQ(std::ranges::find(texts, "one();"), texts.end());

    // Only the loop lies on a path from `start();` to `end();` that the early return does not leave.
    std::vector<std::string_view> between;
    for (auto const& node : flow_->between(find("start();"), find("end();")))
        between.push_back(analysis::syntax::text(node, source_));

    EXPECT_NE(std::ranges::find(between, "inner();"), between.end());
    EXPECT_NE(std::ranges::find(between, "one();"), between.end());
    EXPECT_EQ(std::ranges::find(between, "start();"), between.end());
    EXPECT_EQ(std::ranges::find(between, "end();"), between.end());
}

TEST_F(FlowTest, ReportsTheConditionsOfElseBranchesAndLoops)
{
    load(R"(
void f() {
    if (a) { first(); } else if (b) { second(); } else { third(); }
    for (;;) { forever(); }
    auto later = [] { if (c) { deferred(); } };
}
)");
    auto const conditions = [&](std::string_view at) {
        std::vector<std::string> found;
        for (auto const& condition : flow_->conditionsAt(find(at)))
            found.push_back(std::format("{} {}", analysis::syntax::text(condition.node, source_), condition.value));

        return found;
    };

    EXPECT_EQ(conditions("first()"), (std::vector<std::string>{"a true"}));
    EXPECT_EQ(conditions("second()"), (std::vector<std::string>{"b true", "a false"}));
    EXPECT_EQ(conditions("third()"), (std::vector<std::string>{"b false", "a false"}));
    EXPECT_TRUE(conditions("forever()").empty());

    // The lambda's body runs later, so its conditions are known, but this flow does not contain it.
    EXPECT_EQ(conditions("deferred()"), (std::vector<std::string>{"c true"}));
    EXPECT_FALSE(flow_->elementOf(find("deferred()")).has_value());
    EXPECT_FALSE(flow_->elementOf(flow_->function()).has_value());
}

TEST_F(FlowTest, OrdersExpressionsWithinAStatement)
{
    load(R"(
void f() {
    first(), second();
    pair(left(), right());
    condition() ? yes() : no();
    lhs() && rhs();
    pair(move(), (reset(), use()));
    firstAgain(), (flag() && conditionalReset()), last();
}
)");
    EXPECT_EQ(flow_->order(find("first()"), find("second()")), "before");
    EXPECT_EQ(flow_->order(find("second()"), find("first()")), "after");
    EXPECT_EQ(flow_->order(find("left()"), find("right()")), "unordered");
    EXPECT_EQ(flow_->order(find("yes()"), find("no()")), "exclusive");
    EXPECT_EQ(flow_->order(find("condition()"), find("yes()")), "before");
    EXPECT_EQ(flow_->order(find("lhs()"), find("rhs()")), "before");
    EXPECT_EQ(flow_->latestBefore(find("second()"), {find("first()")}), std::vector<std::size_t>{0});
    EXPECT_EQ(flow_->latestBefore(find("right()"), {find("left()")}), std::vector<std::size_t>{0});
    EXPECT_TRUE(flow_->latestBefore(find("first()"), {find("second()")}).empty());
    EXPECT_EQ(flow_->latestBefore(find("use()"), {find("move()"), find("reset()")}), std::vector<std::size_t>{1});
    EXPECT_EQ(flow_->latest({find("move()"), find("reset()")}), (std::vector<std::size_t>{0, 1}));
    EXPECT_EQ(flow_->latest({find("first()"), find("second()")}), std::vector<std::size_t>{1});
    EXPECT_EQ(flow_->latest({find("firstAgain()"), find("conditionalReset()")}), (std::vector<std::size_t>{0, 1}));
    EXPECT_EQ(
        flow_->latestBefore(find("last()"), {find("firstAgain()"), find("conditionalReset()")}),
        (std::vector<std::size_t>{0, 1})
    );
}

TEST_F(FlowTest, ReachingKeepsSearchingPastAKillOnOneBranch)
{
    load(R"(
void f() {
    move(1);
    use(a);
    if (x) { reset(); }
    use(b);
    if (y) { reset(); } else { reset(); }
    use(c);
    if (z) { move(2); } else { move(3); }
    use(d);
}
)");
    auto const [a, atA] = reaching("use(a)");
    EXPECT_EQ(a, (std::vector<std::string>{"move(1);"}));
    EXPECT_FALSE(atA.entry);

    // `holds` gives up at the kill in the `if`; `reaching` still finds the move on the other path.
    auto const [b, atB] = reaching("use(b)");
    EXPECT_EQ(b, (std::vector<std::string>{"move(1);"}));
    EXPECT_FALSE(atB.entry);

    auto const [c, atC] = reaching("use(c)");
    EXPECT_TRUE(c.empty());
    EXPECT_FALSE(atC.entry);

    auto const [d, atD] = reaching("use(d)");
    EXPECT_EQ(d, (std::vector<std::string>{"move(2);", "move(3);"}));
    EXPECT_FALSE(atD.entry);
}

TEST_F(FlowTest, ReachingCanSkipExceptionPaths)
{
    load(R"(
void f() {
    try {
        move(1);
        risky();
    } catch (...) {
        use(a);
    }
    use(b);
}
)");
    auto const classify = [this](ts::Node const& node, Flow::Kind, std::optional<bool> value) {
        if (!value.has_value() && analysis::syntax::text(node, source_).starts_with("move("))
            return Flow::Classification{.verdict = Flow::Verdict::Gen, .reason = "move"};

        return Flow::Classification{};
    };

    // A handler can start after the move, but only by an exception.
    EXPECT_EQ(flow_->reaching(find("use(a)"), classify, {}).gens.size(), 1);
    auto const withoutExceptions = flow_->reaching(find("use(a)"), classify, {.exceptions = false});
    EXPECT_TRUE(withoutExceptions.gens.empty());
    EXPECT_TRUE(withoutExceptions.unreachable || !withoutExceptions.entry);

    // After the try statement the move still reaches on the normal path.
    EXPECT_EQ(flow_->reaching(find("use(b)"), classify, {.exceptions = false}).gens.size(), 1);
}

TEST_F(FlowTest, RunsMemberInitializersBeforeTheBody)
{
    load(R"(
S::S(int a) : first(a), second(move(1)) {
    use(a);
}
)");
    auto const initializer = flow_->elementOf(find("move(1)"));
    ASSERT_TRUE(initializer.has_value());
    EXPECT_EQ(flow_->elements()[*initializer].node.type(), "field_initializer");

    auto const classify = [this](ts::Node const& node, Flow::Kind, std::optional<bool> value) {
        if (!value.has_value() && analysis::syntax::text(node, source_).contains("move("))
            return Flow::Classification{.verdict = Flow::Verdict::Gen, .reason = "initializer"};

        return Flow::Classification{};
    };
    auto const answer = flow_->reaching(find("use(a)"), classify, {});
    ASSERT_EQ(answer.gens.size(), 1);
    EXPECT_EQ(analysis::syntax::text(answer.gens[0].node, source_), "second(move(1))");
    EXPECT_FALSE(answer.entry);
}

TEST_F(FlowTest, EvaluatesLambdaCapturesWhereTheLambdaIsCreated)
{
    load(R"(
void f() {
    auto later = [kept = move(1)] { use(kept); };
    use(b);
}
)");

    // The init-capture runs in `f`, as part of the declaration that creates the lambda.
    auto const capture = flow_->elementOf(find("move(1)"));
    ASSERT_TRUE(capture.has_value());
    EXPECT_EQ(flow_->elements()[*capture].node.type(), "declaration");
    EXPECT_FALSE(flow_->elementOf(find("use(kept)")).has_value());

    auto const lambda = find("[kept = move(1)] { use(kept); }");
    EXPECT_FALSE(analysis::syntax::isEvaluatedByCall(lambda, find("move(1)")));
    EXPECT_TRUE(analysis::syntax::isEvaluatedByCall(lambda, find("use(kept)")));
    ASSERT_TRUE(analysis::syntax::enclosingFunction(find("move(1)")).has_value());
    EXPECT_EQ(analysis::syntax::enclosingFunction(find("move(1)"))->type(), "function_definition");
    ASSERT_TRUE(analysis::syntax::enclosingFunction(find("use(kept)")).has_value());
    EXPECT_EQ(analysis::syntax::enclosingFunction(find("use(kept)"))->type(), "lambda_expression");
}

TEST_F(FlowTest, ReachingFollowsLoopsAndReportsEntryAndUnreachable)
{
    load(R"(
void f() {
    if (x) { move(1); }
    use(a);
    while (more()) {
        use(b);
        move(2);
    }
    for (;;) {
        reset();
        use(c);
        move(3);
        if (done()) break;
    }
    return;
    use(d);
}
)");
    auto const [a, atA] = reaching("use(a)");
    EXPECT_EQ(a, (std::vector<std::string>{"move(1);"}));
    EXPECT_TRUE(atA.entry);

    // The move later in the loop body reaches the use through the back edge.
    auto const [b, atB] = reaching("use(b)");
    EXPECT_EQ(b, (std::vector<std::string>{"move(1);", "move(2);"}));
    EXPECT_TRUE(atB.entry);

    // The reset at the top of each iteration hides the previous iteration's move.
    auto const [c, atC] = reaching("use(c)");
    EXPECT_TRUE(c.empty());
    EXPECT_FALSE(atC.entry);

    auto const [d, atD] = reaching("use(d)");
    EXPECT_TRUE(d.empty());
    EXPECT_TRUE(atD.unreachable);
}

}  // namespace vibe::testing
