#include "parse/detail/variable.hpp"

#include "core/types.hpp"
#include "parse/detail/grammar.hpp"
#include "parse/detail/helpers.hpp"
#include "parse/detail/scope_manager.hpp"
#include "util/monadic_pipe.hpp"
#include "util/ranges.hpp"
#include "util/treesitter_node.hpp"
#include "util/treesitter_views.hpp"

#include <fn/and_then.hpp>
#include <fn/filter.hpp>
#include <fn/transform.hpp>

#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vibe::detail {

constexpr auto kComment = "comment";

namespace {

namespace grammar = parse::detail::grammar;
namespace views = ts::views;
namespace ranges = vibe::util::ranges;

constexpr auto notComment = ts::notType(kComment);

/**
 * Reads `name : 3` and `name = value` or `name{value}` from the siblings following a field declarator.
 */
void
readFieldInitializer(ts::Node const& declarator, Variable& variable, std::string_view source)
{
    static constexpr auto kBitfieldClause = "bitfield_clause";
    static constexpr auto kInitializerList = "initializer_list";
    static constexpr auto kEqualsSign = "=";

    auto const isBitfield = ts::ofType(kBitfieldClause);

    // A filter view caches its begin and cannot be iterated as const, so build one per use.
    auto const following = [&] { return views::nextSiblings(declarator) | std::views::filter(notComment); };
    auto const initializerOf = [](ts::Node const& next) -> std::optional<ts::Node> {
        if (next.type() == kInitializerList)
            return next;

        if (next.type() == kEqualsSign)
            return views::nextNamedSiblings(next) | std::views::filter(notComment) | ranges::first;

        return std::nullopt;
    };
    auto const width =
        following() | std::views::take_while(isBitfield) | ranges::last | fn::and_then(ts::namedChildAt(0));
    auto const initializer =
        following() | std::views::drop_while(isBitfield) | ranges::first | fn::and_then(initializerOf);
    variable.bitWidth = (width | fn::transform(ts::textIn(source))).value_or(std::move(variable.bitWidth));
    variable.initializer = (initializer | fn::transform(ts::textIn(source))).value_or(std::move(variable.initializer));
}

}  // namespace

void
collectVariable(
    ts::Node const& declaration,
    ts::Node const& declarator,
    std::string_view source,
    SourceRange location,
    std::optional<Document> const& doc,
    std::vector<TemplateParameter> const& templateParams,
    Context& context,
    ScopeManager const& scopes
)
{
    static constexpr auto kUnionSpecifier = "union_specifier";
    static constexpr auto kName = "name";
    static constexpr auto kScopeSeparator = "::";
    static constexpr auto kStorageClassSpecifier = "storage_class_specifier";
    static constexpr auto kStatic = "static";
    static constexpr auto kConstexpr = "constexpr";
    static constexpr auto kValue = "value";
    static constexpr auto kFieldDeclaration = "field_declaration";

    if (ParserHelper::isLocalDeclaration(declaration))
        return;

    auto anonymousUnion = scopes.currentAnonymousUnion();
    auto const unnamedUnion = declaration.parent()
        | fn::and_then(ts::parentOf)
        | fn::filter(ts::ofType(kUnionSpecifier))
        | fn::filter([](ts::Node const& record) { return not record.childByFieldName(kName).has_value(); });
    if (not anonymousUnion.has_value() && unnamedUnion.has_value())
        return;  // Fields of an unnamed union with a named object are not injected.

    auto typeDeclarator = declarator;
    auto const initialized = declarator.type() == "init_declarator";
    if (initialized) {
        auto inner = declarator.childByFieldName(grammar::kDeclaratorField);
        if (not inner.has_value())
            return;

        typeDeclarator = *inner;
    }

    auto name = ParserHelper::declaratorName(typeDeclarator);
    if (not name.has_value() || name->isMissing())
        return;

    auto spelling = name->text(source);
    auto type = ParserHelper::declaredType(declaration, typeDeclarator, *name, source);
    if (type.empty())
        return;

    auto const access = scopes.currentAccess();
    Variable variable{
        .locations = {std::move(location)},
        .name = spelling.starts_with(kScopeSeparator) ? std::move(spelling) : scopes.qualify(spelling),
        .className = access.empty() ? "" : scopes.getQualifiedName(""),
        .type = std::move(type),
        .templateParams = templateParams,
        .access = access,
        .isStatic = access.empty() && anonymousUnion.has_value(),
        .doc = doc,
        .anonymousUnion = std::move(anonymousUnion),
    };
    auto const specifiers = [&](std::string_view kind, std::string_view spelling) {
        return views::namedChildren(declaration)
            | std::views::filter(ts::ofType(kind))
            | ranges::any(ts::spelledAs(source, spelling));
    };
    variable.isStatic |= specifiers(kStorageClassSpecifier, kStatic);
    variable.isConstexpr |= specifiers(grammar::kTypeQualifier, kConstexpr);
    if (initialized) {
        if (auto initializer = declarator.childByFieldName(kValue); initializer.has_value())
            variable.initializer = initializer->text(source);
    } else if (declaration.type() == kFieldDeclaration) {
        readFieldInitializer(typeDeclarator, variable, source);
    }

    context.variables.push_back(std::move(variable));
}

}  // namespace vibe::detail
