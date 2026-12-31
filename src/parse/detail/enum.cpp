#include "parse/detail/enum.hpp"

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

#include <ranges>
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
EnumCommand::execute(ts::Node const& node, std::string_view source, Context& ctx, ScopeManager& scopes) const
{
    static constexpr auto kBody = "body";
    static constexpr auto kBase = "base";
    static constexpr auto kClass = "class";
    static constexpr auto kStruct = "struct";
    static constexpr auto kValue = "value";
    static constexpr auto kEnumerator = "enumerator";

    namespace grammar = parse::detail::grammar;
    auto const name = node.childByFieldName(grammar::kNameField);
    if (ParserHelper::isLocalDeclaration(node))
        return {};

    auto const body = node.childByFieldName(kBody);
    auto const base = node.childByFieldName(kBase);

    // An elaborated type specifier such as enum Mode *mode is a reference to Mode.
    if (not body.has_value() && (not name.has_value() || not isFollowedBySemicolon(node)))
        return {};

    auto const location = declarationRange(node);
    Enum definition{
        .locations = {location},
        .name = name.has_value() ? scopes.qualify(name->text(source)) : "",
        .access = scopes.getCurrentClass() ? scopes.currentAccess() : "",
        .doc = DocAttachment::documentationFor(ctx, location),
    };
    if (base.has_value())
        definition.underlyingType = base->text(source);

    definition.isScoped = views::children(node) | ranges::any(ts::ofType(kClass, kStruct));

    auto const enumerator = [&](ts::Node const& entry) {
        return entry.childByFieldName(grammar::kNameField) | fn::transform([&](ts::Node const& entryName) {
                   auto const range = sourceRange(entry);

                   return Enumerator{
                       .locations = {range},
                       .name = entryName.text(source),
                       .initializer = fieldText(entry, kValue, source),
                       .doc = DocAttachment::documentationFor(ctx, range),
                   };
               });
    };
    if (body.has_value()) {
        definition.enumerators = views::namedChildren(*body)
            | std::views::filter(ts::ofType(kEnumerator))
            | ranges::filterMap(enumerator)
            | std::ranges::to<std::vector>();
        if (!definition.name.empty())
            ctx.namedTypes.try_emplace(definition.name, location);
    }

    ctx.enums.push_back(std::move(definition));

    return {};
}

}  // namespace vibe::detail
