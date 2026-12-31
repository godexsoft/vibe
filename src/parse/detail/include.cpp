#include "parse/detail/include.hpp"

#include "core/types.hpp"
#include "parse/detail/helpers.hpp"
#include "parse/detail/scanner_command.hpp"
#include "util/treesitter_node.hpp"

#include <string>
#include <string_view>

namespace vibe::detail {

std::expected<void, std::string>
IncludeCommand::execute(ts::Node const& node, std::string_view source, Context& ctx, ScopeManager&) const
{
    static constexpr auto kPath = "path";
    static constexpr auto kStringLiteral = "string_literal";
    static constexpr auto kSystemLibString = "system_lib_string";
    static constexpr auto kDelimiters = 2uz;

    auto const path = node.childByFieldName(kPath);

    // A computed include such as `#include CONFIG_H` names a macro, not a path.
    if (not path.has_value() || (path->type() != kStringLiteral && path->type() != kSystemLibString))
        return {};

    auto const spelling = path->text(source);
    if (spelling.size() < kDelimiters)
        return {};

    // The file's own entry is completed with its name and extent once scanning finishes.
    if (ctx.files.empty())
        ctx.files.emplace_back();

    ctx.files.front().includes.push_back({
        .location = sourceRange(node),
        .path = spelling.substr(1, spelling.size() - kDelimiters),
        .isSystem = path->type() == kSystemLibString,
    });

    return {};
}

}  // namespace vibe::detail
