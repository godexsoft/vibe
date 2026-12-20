#include "parse/detail/macro.hpp"

#include "core/types.hpp"
#include "parse/detail/doc_attachment.hpp"
#include "parse/detail/grammar.hpp"
#include "parse/detail/helpers.hpp"
#include "parse/detail/scanner_command.hpp"
#include "util/monadic_pipe.hpp"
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

}  // namespace

std::expected<void, std::string>
MacroCommand::execute(ts::Node const& node, std::string_view source, Context& ctx, ScopeManager&) const
{
    static constexpr auto kPreprocFunctionDef = "preproc_function_def";
    static constexpr auto kIdentifier = "identifier";
    static constexpr auto kEllipsis = "...";
    static constexpr auto kValue = "value";

    namespace grammar = parse::detail::grammar;
    auto const name = node.childByFieldName(grammar::kNameField);
    if (not name.has_value() || name->isMissing())
        return {};

    auto const location = sourceRange(node);
    Macro macro{
        .locations = {location},
        .name = name->text(source),
        .isFunctionLike = node.type() == kPreprocFunctionDef,
        .doc = DocAttachment::documentationFor(ctx, location),
    };
    auto const parameterNames = [&](ts::Node const& params) {
        return views::children(params)
            | std::views::filter(ts::ofType(kIdentifier, kEllipsis))
            | std::views::transform(ts::textIn(source))
            | std::ranges::to<std::vector>();
    };
    macro.parameters = (node.childByFieldName(grammar::kParametersField) | fn::transform(parameterNames))
                           .value_or(std::vector<std::string>{});
    macro.replacement = fieldText(node, kValue, source);
    ctx.macros.push_back(std::move(macro));

    return {};
}

}  // namespace vibe::detail
