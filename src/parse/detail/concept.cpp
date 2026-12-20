#include "parse/detail/concept.hpp"

#include "core/constants.hpp"
#include "core/types.hpp"
#include "parse/detail/doc_attachment.hpp"
#include "parse/detail/grammar.hpp"
#include "parse/detail/helpers.hpp"
#include "parse/detail/scope_manager.hpp"
#include "util/ranges.hpp"
#include "util/treesitter_node.hpp"
#include "util/treesitter_views.hpp"

#include <format>
#include <ranges>
#include <string>
#include <string_view>

namespace vibe::detail {

std::expected<void, std::string>
ConceptCommand::execute(ts::Node const& node, std::string_view source, Context& ctx, ScopeManager& scopeManager) const
{
    static constexpr auto kComment = "comment";
    static constexpr auto kErrorNodeType = "ERROR";

    auto name = node.childByFieldName(parse::detail::grammar::kNameField);
    if (not name.has_value())
        return {};

    auto const constraint =
        ts::views::nextNamedSiblings(*name) | std::views::filter(ts::notType(kComment)) | vibe::util::ranges::first;

    if (not constraint.has_value() || constraint->isMissing() || constraint->type() == kErrorNodeType)
        return {};

    auto const location = declarationRange(node);
    ctx.concepts.push_back({
        .locations = {location},
        .name = std::format(
            "{}{}{}", scopeManager.getQualifiedCurrentNamespace(), constants::kNamespaceDelimiter, name->text(source)
        ),
        .templateParams = ParserHelper::findTemplateParameters(node, source),
        .constraint = constraint->text(source),
        .constraintLocation = sourceRange(*constraint),
        .doc = DocAttachment::documentationFor(ctx, location),
    });

    return {};
}

}  // namespace vibe::detail
