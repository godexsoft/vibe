#include "parse/detail/namespace.hpp"

#include "core/constants.hpp"
#include "core/types.hpp"
#include "parse/detail/doc_attachment.hpp"
#include "parse/detail/grammar.hpp"
#include "parse/detail/helpers.hpp"
#include "parse/detail/scope_manager.hpp"
#include "util/treesitter_node.hpp"
#include "util/util.hpp"

#include <algorithm>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace vibe::detail {
namespace {

namespace grammar = vibe::parse::detail::grammar;

}  // namespace

std::expected<void, std::string>
NamespaceCommand::execute(ts::Node const& node, std::string_view source, Context& ctx, ScopeManager& scopeManager) const
{
    static constexpr auto kInlineKeyword = "inline";
    if (auto maybeName = node.childByFieldName(grammar::kNameField); maybeName.has_value()) {
        std::string const namespaceName = maybeName->text(source);

        auto const first = node.child(0);
        if (first.has_value() && first->type() == kInlineKeyword) {
            auto scope = scopeManager.qualify("");
            scope.resize(scope.size() - constants::kNamespaceDelimiter.size());
            ctx.scopeBindings.push_back({
                .scope = scope,
                .name = namespaceName,
                .target = std::format("{}{}{}", scope, constants::kNamespaceDelimiter, namespaceName),
                .location = declarationRange(node),
                .inlineNamespace = true,
            });
        }

        auto namespaceParts = util::splitNamespace(namespaceName);

        for (auto const& name : namespaceParts) {
            scopeManager.pushScope(ScopeManager::ScopeType::Namespace, name, node.startByte(), node.endByte());

            std::string const qualifiedNs = scopeManager.getQualifiedCurrentNamespace();
            auto const existing = std::ranges::find(ctx.namespaces, qualifiedNs, &Namespace::name);
            if (existing == ctx.namespaces.end()) {
                ctx.namespaces.push_back({
                    .locations = {declarationRange(node)},
                    .name = qualifiedNs,
                    .doc = (name == namespaceParts.back())
                        ? DocAttachment::documentationFor(ctx, declarationRange(node))
                        : std::nullopt,
                });
            } else {
                existing->locations.push_back(declarationRange(node));
                if (name == namespaceParts.back()) {
                    auto doc = DocAttachment::documentationFor(ctx, declarationRange(node));
                    if (!existing->doc)
                        existing->doc = std::move(doc);
                }
            }
        }
    }

    return {};
}

}  // namespace vibe::detail
