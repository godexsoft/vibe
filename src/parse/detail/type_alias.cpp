#include "parse/detail/type_alias.hpp"

#include "core/types.hpp"
#include "parse/detail/doc_attachment.hpp"
#include "parse/detail/grammar.hpp"
#include "parse/detail/helpers.hpp"
#include "parse/detail/scope_manager.hpp"
#include "util/monadic_pipe.hpp"
#include "util/ranges.hpp"
#include "util/treesitter_node.hpp"
#include "util/treesitter_views.hpp"

#include <fn/transform.hpp>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vibe::detail {
namespace {

namespace views = ts::views;
namespace ranges = vibe::util::ranges;

}  // namespace

std::expected<void, std::string>
TypeAliasCommand::execute(ts::Node const& node, std::string_view source, Context& ctx, ScopeManager& scopes) const
{
    static constexpr auto kAliasDeclaration = "alias_declaration";

    namespace grammar = parse::detail::grammar;
    auto const type = node.childByFieldName(grammar::kTypeField);
    if (not type.has_value() || ParserHelper::isLocalDeclaration(node))
        return {};

    auto const location = declarationRange(node);
    auto const isTemplated = (node.parent() | fn::transform(ts::ofType(grammar::kTemplateDeclaration))).value_or(false);
    auto const templateParams =
        isTemplated ? ParserHelper::findTemplateParameters(node, source) : std::vector<TemplateParameter>{};
    auto const doc = DocAttachment::documentationFor(ctx, location);
    auto alias = [&](ts::Node const& name, std::string target, bool isTypedef) {
        return TypeAlias{
            .locations = {location},
            .name = scopes.qualify(name.text(source)),
            .templateParams = templateParams,
            .targetType = std::move(target),
            .isTypedef = isTypedef,
            .access = scopes.getCurrentClass() ? scopes.currentAccess() : "",
            .doc = doc,
        };
    };

    if (node.type() == kAliasDeclaration) {
        auto const aliasOf = [&](ts::Node const& name) { return alias(name, type->text(source), false); };
        if (auto aliased = node.childByFieldName(grammar::kNameField) | fn::transform(aliasOf); aliased.has_value())
            ctx.typeAliases.push_back(std::move(*aliased));

        return {};
    }

    auto const typedefOf = [&](ts::Node const& declarator) {
        return ParserHelper::declaratorName(declarator) | fn::transform([&](ts::Node const& name) {
                   return alias(name, ParserHelper::declaredType(node, declarator, name, source), true);
               });
    };
    ctx.typeAliases.append_range(views::fieldChildren(node, grammar::kDeclaratorField) | ranges::filterMap(typedefOf));

    return {};
}

}  // namespace vibe::detail
