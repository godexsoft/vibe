#include "parse/detail/module.hpp"

#include "core/types.hpp"
#include "parse/detail/doc_attachment.hpp"
#include "parse/detail/helpers.hpp"
#include "parse/detail/scanner_command.hpp"
#include "util/monadic_pipe.hpp"
#include "util/ranges.hpp"
#include "util/treesitter_node.hpp"
#include "util/treesitter_views.hpp"

#include <fn/transform.hpp>

#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>

namespace vibe::detail {
namespace {

namespace views = ts::views;
namespace ranges = vibe::util::ranges;

std::string
readPartition(ts::Node const& node, std::string_view source)
{
    static constexpr auto kPartition = "partition";

    auto partition = fieldText(node, kPartition, source);
    if (partition.starts_with(':'))
        partition.erase(0, 1);

    return partition;
}

bool
isExported(ts::Node const& node)
{
    static constexpr auto kExport = "export";
    static constexpr auto kExportDeclaration = "export_declaration";

    return (node.child(0) | fn::transform(ts::ofType(kExport))).value_or(false)
        || (node.parent() | fn::transform(ts::ofType(kExportDeclaration))).value_or(false);
}

}  // namespace

std::expected<void, std::string>
ModuleCommand::execute(ts::Node const& node, std::string_view source, Context& ctx, ScopeManager&) const
{
    static constexpr auto kModuleDeclaration = "module_declaration";
    static constexpr auto kName = "name";
    static constexpr auto kGlobalModuleFragmentDeclaration = "global_module_fragment_declaration";
    static constexpr auto kImportDeclaration = "import_declaration";
    static constexpr auto kHeader = "header";
    static constexpr auto kPrivateModuleFragmentDeclaration = "private_module_fragment_declaration";
    static constexpr auto kDeclarationList = "declaration_list";
    static constexpr auto kComment = "comment";
    static constexpr auto kOpenBrace = "{";

    auto const location = sourceRange(node);
    if (node.type() == kModuleDeclaration) {
        auto name = fieldText(node, kName, source);
        if (name.empty())
            return {};

        ModuleUnit unit{
            .locations = {location},
            .name = std::move(name),
            .partition = readPartition(node, source),
            .isInterface = isExported(node),
            .doc = DocAttachment::documentationFor(ctx, location),
        };

        // The global fragment of this unit precedes it, after any earlier module declaration.
        unit.globalFragment = views::prevNamedSiblings(node)
            | std::views::take_while(ts::notType(kModuleDeclaration))
            | std::views::filter(ts::ofType(kGlobalModuleFragmentDeclaration))
            | ranges::first
            | fn::transform([](ts::Node const& fragment) { return sourceRange(fragment); });
        ctx.modules.push_back(std::move(unit));
    } else if (node.type() == kImportDeclaration) {
        ModuleImport import{
            .location = location,
            .name = fieldText(node, kName, source),
            .partition = readPartition(node, source),
            .header = fieldText(node, kHeader, source),
            .isExported = isExported(node),
        };
        if (ctx.modules.empty()) {
            ctx.imports.push_back(std::move(import));
        } else {
            ctx.modules.back().imports.push_back(std::move(import));
        }
    } else if (!ctx.modules.empty()) {
        auto& unit = ctx.modules.back();
        if (node.type() == kPrivateModuleFragmentDeclaration) {
            unit.privateFragment = location;
        } else if (views::namedChildren(node) | ranges::any(ts::ofType(kImportDeclaration))) {
            // Tree-sitter wraps `export import` around the import node, which the branch above handles.
        } else if (
            auto declarations =
                views::namedChildren(node) | std::views::filter(ts::ofType(kDeclarationList)) | ranges::first;
            declarations.has_value()
        ) {
            for (auto const& child : views::namedChildren(*declarations) | std::views::filter(ts::notType(kComment))) {
                unit.exports.push_back({.location = sourceRange(child), .declaration = child.text(source)});
            }
        } else {
            if (views::children(node) | ranges::any(ts::ofType(kOpenBrace))) {
                auto const exported = [&](ts::Node const& child) {
                    return ModuleExport{
                        .location = sourceRange(child),
                        .declaration = child.text(source),
                    };
                };
                unit.exports.append_range(
                    views::namedChildren(node)
                    | std::views::filter(ts::notType(kComment))
                    | std::views::transform(exported)
                );
            } else {
                unit.exports.push_back({.location = location, .declaration = node.text(source)});
            }
        }
    }

    return {};
}

}  // namespace vibe::detail
