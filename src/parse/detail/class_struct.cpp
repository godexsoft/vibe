#include "parse/detail/class_struct.hpp"

#include "core/types.hpp"
#include "parse/detail/class_struct_types.hpp"
#include "parse/detail/doc_attachment.hpp"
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

constexpr auto kBody = "body";
constexpr auto kTemplateType = "template_type";

namespace {

namespace grammar = vibe::parse::detail::grammar;

namespace views = ts::views;
namespace ranges = vibe::util::ranges;

/**
 * An inline friend definition is shown by its declaration, without the body.
 */
std::string
friendSignature(ts::Node const& declaration, std::string_view source)
{
    static constexpr auto kTRN = " \t\r\n";
    static constexpr auto kFunctionDefinition = "function_definition";

    auto const signature = [&](ts::Node const& definition) {
        return definition.childByFieldName(kBody) | fn::transform([&](ts::Node const& body) {
                   auto const prefix =
                       source.substr(declaration.startByte(), body.startByte() - declaration.startByte());
                   auto const last = prefix.find_last_not_of(kTRN);

                   return std::string(prefix.substr(0, last + 1)) + ';';
               });
    };

    // A misread `constexpr friend auto` definition is its own friend declaration.
    if (declaration.type() == kFunctionDefinition)
        return signature(declaration).value_or(declaration.text(source));

    return (views::namedChildren(declaration)
            | std::views::filter(ts::ofType(kFunctionDefinition))
            | ranges::filterMap(signature)
            | ranges::first)
        .value_or(declaration.text(source));
}

std::vector<BaseClass>
readBases(ts::Node const& clause, std::string const& defaultAccess, std::string_view source)
{
    static constexpr auto kTypeIdentifier = "type_identifier";
    static constexpr auto kQualifiedIdentifier = "qualified_identifier";
    static constexpr auto kDecltype = "decltype";
    static constexpr auto kComma = ",";
    static constexpr auto kAccessSpecifier = "access_specifier";
    static constexpr auto kVirtual = "virtual";

    auto const isBaseType = ts::ofType(kTypeIdentifier, kQualifiedIdentifier, kTemplateType, kDecltype);
    auto const step = [&](BaseScan scan, ts::Node const& part) {
        auto const kind = part.type();
        if (kind == kComma) {
            scan.access = scan.defaultAccess;
            scan.isVirtual = false;
        } else if (kind == kAccessSpecifier) {
            scan.access = part.text(source);
        } else if (kind == kVirtual) {
            scan.isVirtual = true;
        } else if (isBaseType(part)) {
            scan.bases.push_back({
                .location = sourceRange(part),
                .type = part.text(source),
                .access = scan.access,
                .isVirtual = scan.isVirtual,
            });
        }

        return scan;
    };

    return (views::children(clause)
            | ranges::fold(BaseScan{.defaultAccess = defaultAccess, .access = defaultAccess}, step))
        .bases;
}

RecordDetails
extractRecordDetails(ts::Node const& node, std::string_view source, Context& ctx, ScopeManager const& scopes)
{
    static constexpr auto kBaseClassClause = "base_class_clause";
    static constexpr auto kFriendDeclaration = "friend_declaration";

    RecordDetails details;
    if (auto owner = scopes.getCurrentClass(); owner.has_value()) {
        details.enclosingRecord = scopes.getQualifiedName(*owner);
        details.access = scopes.currentAccess();
    }

    std::string const defaultAccess = node.type() == grammar::kClassSpecifier ? "private" : "public";
    details.bases = views::namedChildren(node)
        | std::views::filter(ts::ofType(kBaseClassClause))
        | std::views::transform([&](ts::Node const& clause) { return readBases(clause, defaultAccess, source); })
        | std::views::join
        | std::views::as_rvalue
        | std::ranges::to<std::vector>();

    auto const toFriend = [&](ts::Node const& declaration) {
        auto const location = declarationRange(declaration);

        return FriendDeclaration{
            .location = location,
            .declaration = declaration.text(source),
            .doc = DocAttachment::documentationFor(ctx, location),
            .signature = friendSignature(declaration, source),
        };
    };

    // A friend template is wrapped in its template declaration, and a misread `constexpr friend
    // auto` declaration is a friend without a friend declaration.
    auto const friendOf = [&](ts::Node const& member) -> std::optional<ts::Node> {
        auto declaration = member;
        while (declaration.type() == grammar::kTemplateDeclaration) {
            auto const inner = views::namedChildren(declaration) | std::views::drop(1) | ranges::first;
            if (not inner.has_value())
                return std::nullopt;

            declaration = *inner;
        }

        if (declaration.type() == kFriendDeclaration || isFriendPlaceholder(declaration, source))
            return declaration;

        return std::nullopt;
    };
    auto const friendsIn = [&](ts::Node const& body) {
        return views::namedChildren(body)
            | ranges::filterMap(friendOf)
            | std::views::transform(toFriend)
            | std::ranges::to<std::vector>();
    };
    details.friends =
        (node.childByFieldName(kBody) | fn::transform(friendsIn)).value_or(std::vector<FriendDeclaration>{});

    return details;
}

}  // namespace

std::expected<void, std::string>
ClassStructCommand::execute(
    ts::Node const& node,
    std::string_view source,
    Context& ctx,
    ScopeManager& scopeManager
) const
{
    static constexpr auto kUnionSpecifier = "union_specifier";
    static constexpr auto kFieldDeclaration = "field_declaration";
    static constexpr auto kExplicitSpecialization = "explicit-specialization";
    static constexpr auto kPartialSpecialization = "partial-specialization";
    static constexpr auto kPrimary = "primary";
    static constexpr auto kRequiresClause = "requires_clause";

    if (ParserHelper::isLocalDeclaration(node))
        return {};

    auto const name = node.childByFieldName(grammar::kNameField);
    if (not name.has_value()) {
        if (node.type() != kUnionSpecifier || not node.childByFieldName(kBody).has_value())
            return {};

        auto location = declarationRange(node);
        if (auto const parent = node.parent() | fn::filter(ts::ofType(grammar::kDeclaration, kFieldDeclaration));
            parent.has_value()) {
            // A union declaring a named object is a field type, not an anonymous union.
            if (views::fieldChildren(*parent, grammar::kDeclaratorField) | ranges::any(ts::notMissing))
                return {};

            location = declarationRange(*parent);
        } else if (not isFollowedBySemicolon(node)) {
            return {};
        }

        ctx.unions.push_back({
            .locations = {location},
            .doc = DocAttachment::documentationFor(ctx, location),
            .record = extractRecordDetails(node, source, ctx, scopeManager),
        });
        scopeManager.pushAnonymousUnion(std::move(location));
        return {};
    }

    auto const className = name->text(source);
    auto const type = node.type();

    // A bodiless specifier is a declaration only as `struct S;`; elsewhere it names a type, as in `T<struct tag>`.
    if (not node.childByFieldName(kBody).has_value() && not isFollowedBySemicolon(node))
        return {};

    auto scopeType = ScopeManager::ScopeType::Union;
    if (type == grammar::kClassSpecifier) {
        scopeType = ScopeManager::ScopeType::Class;
    } else if (type == grammar::kStructSpecifier) {
        scopeType = ScopeManager::ScopeType::Struct;
    }

    auto details = extractRecordDetails(node, source, ctx, scopeManager);
    auto const templateKind = [&](ts::Node const& parent) -> std::optional<std::string> {
        if (parent.type() == grammar::kTemplateInstantiation)
            return ParserHelper::instantiationKind(parent);

        if (parent.type() != grammar::kTemplateDeclaration)
            return std::nullopt;

        auto const isSpecialization = parent.childByFieldName(grammar::kParametersField)
            | fn::transform([](ts::Node const& list) { return list.namedChildCount() == 0; });
        if (isSpecialization.value_or(false))
            return kExplicitSpecialization;

        return name->type() == kTemplateType ? kPartialSpecialization : kPrimary;
    };
    details.templateKind = (node.parent() | fn::and_then(templateKind)).value_or(std::move(details.templateKind));
    if (auto const parent = node.parent(); parent && parent->type() == grammar::kTemplateDeclaration) {
        details.requiresClauses = views::namedChildren(*parent)
            | std::views::filter(ts::ofType(kRequiresClause))
            | std::views::transform([&](ts::Node const& clause) { return clause.text(source); })
            | std::ranges::to<std::vector>();
    }

    auto const qualifiedName = scopeManager.qualify(className);
    auto const location = declarationRange(node);
    auto const declaringObjects =
        node.parent() | fn::filter([](ts::Node const& parent) { return isRecordDefinitionWithObjects(parent); });
    auto doc = declaringObjects.has_value()
        ? DocAttachment::documentationFor(
              ctx,
              declarationRange(*declaringObjects),
              DocAttachment::Attachment::Exclusive,
              DocAttachment::Position::Leading
          )
        : DocAttachment::documentationFor(ctx, location);
    auto templateParams = ParserHelper::findTemplateParameters(node, source);
    scopeManager.pushScope(scopeType, className, node.startByte(), node.endByte());

    auto const publish = [&](auto& entities) {
        entities.push_back({
            .locations = {location},
            .name = qualifiedName,
            .templateParams = std::move(templateParams),
            .doc = std::move(doc),
            .record = std::move(details),
        });
    };
    if (scopeType == ScopeManager::ScopeType::Class) {
        publish(ctx.classes);
    } else if (scopeType == ScopeManager::ScopeType::Struct) {
        publish(ctx.structs);
    } else {
        publish(ctx.unions);
    }

    return {};
}

}  // namespace vibe::detail
