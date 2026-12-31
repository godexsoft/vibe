#include "parse/detail/comment.hpp"

#include "core/constants.hpp"
#include "core/types.hpp"
#include "parse/detail/comment_types.hpp"
#include "parse/detail/doc_extractor.hpp"
#include "parse/detail/helpers.hpp"
#include "parse/detail/scope_manager.hpp"
#include "util/monadic_pipe.hpp"
#include "util/ranges.hpp"
#include "util/treesitter_node.hpp"
#include "util/treesitter_views.hpp"

#include <fn/filter.hpp>
#include <fn/transform.hpp>

#include <format>
#include <functional>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vibe::detail {

constexpr auto kComment = "comment";

namespace {

namespace views = ts::views;
namespace ranges = vibe::util::ranges;

constexpr auto kWhitespace = " \t\n\r";
constexpr auto isComment = ts::ofType(kComment);

bool
isDocCommentText(std::string_view text)
{
    static constexpr auto kDoxygenBlockOpen = "/**";
    static constexpr auto kDoxygenExtraStarOpen = "/***";
    static constexpr auto kDoxygenBangBlockOpen = "/*!";

    return (text.starts_with(kDoxygenBlockOpen) && !text.starts_with(kDoxygenExtraStarOpen))
        || text.starts_with(kDoxygenBangBlockOpen)
        || parse::detail::isLineDocComment(text);
}

GroupMarker
groupMarker(std::string_view comment)
{
    static constexpr auto kBlockCommentOpen = "/*";
    static constexpr auto kBlockCommentClose = "*/";
    static constexpr auto kAtGroupOpen = "@{";
    static constexpr auto kAtGroupOpenWithSpace = "@{ ";
    static constexpr auto kBackslashGroupOpen = "\\{";
    static constexpr auto kBackslashGroupOpenWithSpace = "\\{ ";
    static constexpr auto kAtGroupClose = "@}";
    static constexpr auto kBackslashGroupClose = "\\}";

    if (!isDocCommentText(comment))
        return GroupMarker::None;

    if (comment.starts_with(kBlockCommentOpen) && comment.ends_with(kBlockCommentClose))
        comment.remove_suffix(2);

    if (comment.size() < 3)
        return GroupMarker::None;

    comment.remove_prefix(3);
    auto const start = comment.find_first_not_of(kWhitespace);
    if (start == std::string_view::npos)
        return GroupMarker::None;

    comment = comment.substr(start, comment.find_last_not_of(kWhitespace) - start + 1);
    if (comment == kAtGroupOpen
        || comment.starts_with(kAtGroupOpenWithSpace)
        || comment == kBackslashGroupOpen
        || comment.starts_with(kBackslashGroupOpenWithSpace))
        return GroupMarker::Open;

    if (comment == kAtGroupClose || comment == kBackslashGroupClose)
        return GroupMarker::Close;

    return GroupMarker::None;
}

void
registerGroup(ts::Node const& opening, std::string_view source, ScopeManager& scopes)
{
    static constexpr auto kFieldDeclarationList = "field_declaration_list";
    static constexpr auto kDeclarationList = "declaration_list";
    static constexpr auto kTranslationUnit = "translation_unit";

    auto const isGroupScope = ts::ofType(kFieldDeclarationList, kDeclarationList, kTranslationUnit);
    if (not(opening.parent() | fn::transform(isGroupScope)).value_or(false))
        return;

    // A group ends at the next marker; a nested opening marker leaves this group unclosed.
    auto const markerOf = [&](ts::Node const& comment) { return groupMarker(ts::spellingIn(source)(comment)); };
    auto const isMarker = [&](ts::Node const& comment) { return markerOf(comment) != GroupMarker::None; };
    auto const closing = views::nextNamedSiblings(opening)
        | std::views::filter(isComment)
        | std::views::filter(isMarker)
        | ranges::first
        | fn::filter([&](ts::Node const& marker) { return markerOf(marker) == GroupMarker::Close; });
    if (not closing.has_value())
        return;

    auto location = sourceRange(opening);
    location.end = sourceRange(*closing).end;
    auto const isOpen = [&](ts::Node const& sibling) { return sibling != *closing; };
    for (auto const member : views::nextNamedSiblings(opening)
             | std::views::take_while(isOpen)
             | std::views::filter(std::not_fn(isComment))
             | std::views::transform(ts::startByteOf))
        scopes.setMemberGroup(member, location);
}

/**
 * The qualified name of the namespaces and records enclosing @p node, e.g. `::outer::Record`.
 */
std::string
commentScope(ts::Node const& node, std::string_view source)
{
    static constexpr auto kNamespaceDefinition = "namespace_definition";
    static constexpr auto kClassSpecifier = "class_specifier";
    static constexpr auto kStructSpecifier = "struct_specifier";
    static constexpr auto kUnionSpecifier = "union_specifier";
    static constexpr auto kName = "name";

    auto const prepend = [](std::string scope, std::string name) {
        return std::format("{}{}{}", constants::kNamespaceDelimiter, name, scope);
    };

    return views::ancestors(node)
        | std::views::filter(ts::ofType(kNamespaceDefinition, kClassSpecifier, kStructSpecifier, kUnionSpecifier))
        | ranges::filterMap(ts::field(kName))
        | std::views::transform(ts::textIn(source))
        | ranges::fold(std::string{}, prepend);
}

/**
 * Whether only whitespace separates @p first from @p second.
 */
bool
isAdjacent(ts::Node const& first, ts::Node const& second, std::string_view source)
{
    auto const gap = source.substr(first.endByte(), second.startByte() - first.endByte());
    return gap.find_first_not_of(kWhitespace) == std::string_view::npos;
}

}  // namespace

bool
isMemberGroupStart(std::string_view comment)
{
    return groupMarker(comment) == GroupMarker::Open;
}

std::expected<void, std::string>
CommentCommand::execute(ts::Node const& node, std::string_view source, Context& ctx, ScopeManager& scopes) const
{
    static constexpr auto kAccessSpecifier = "access_specifier";
    static constexpr auto kFunctionDefinition = "function_definition";
    static constexpr auto kDeclaration = "declaration";
    static constexpr auto kFieldDeclaration = "field_declaration";

    namespace docs = parse::detail;

    // The source walk visits each token in a grouped line comment.
    if (!ctx.comments.empty() && node.startByte() < ctx.comments.back().location.end.byte)
        return {};

    auto const startText = node.text(source);
    if (!isDocComment(startText))
        return {};

    auto const marker = groupMarker(startText);
    if (marker != GroupMarker::None) {
        if (marker == GroupMarker::Open)
            registerGroup(node, source, scopes);

        auto location = sourceRange(node);
        location.file = ctx.sourcePath;
        ctx.comments.push_back({.location = std::move(location), .text = startText});
        return {};
    }

    auto const trailing = docs::isTrailingDocComment(startText);

    // Consecutive line comments of the same kind form one block.
    auto const continuesBlock = [&](ts::Node const& previous) {
        return [&, previous](ts::Node const& next) {
            auto const nextText = ts::spellingIn(source)(next);

            return isComment(next)
                && next.startPoint().row == previous.endPoint().row + 1
                && isAdjacent(previous, next, source)
                && docs::isLineDocComment(nextText)
                && docs::isTrailingDocComment(nextText) == trailing
                && groupMarker(nextText) == GroupMarker::None;
        };
    };
    auto const nextLine = [&](ts::Node const& previous) {
        return previous.nextNamedSibling() | fn::filter(continuesBlock(previous));
    };
    auto const last =
        docs::isLineDocComment(startText) ? (views::iterate(node, nextLine) | ranges::last).value_or(node) : node;

    auto location = sourceRange(node);
    location.file = ctx.sourcePath;
    location.end = sourceRange(last).end;
    std::string commentText(source.substr(location.start.byte, location.end.byte - location.start.byte));
    auto const toRange = [](ts::Node const& owner) { return sourceRange(owner); };
    auto const trailingOwner = [&] {
        return node.prevNamedSibling()
            | fn::filter(std::not_fn(isComment))
            | fn::filter([&](ts::Node const& previous) { return previous.endPoint().row == node.startPoint().row; });
    };
    auto const leadingOwner = [&] {
        // A group opening marker between the comment and its declaration is skipped.
        auto const groupStart = last.nextNamedSibling() | fn::filter([&](ts::Node const& next) {
                                    return isComment(next)
                                        && isAdjacent(last, next, source)
                                        && isMemberGroupStart(ts::spellingIn(source)(next));
                                });
        auto predecessor = groupStart.value_or(last);

        // Non-documentation comments can annotate a declaration after its doc comment.
        while (auto next = predecessor.nextNamedSibling()) {
            if (!isComment(*next) || !isAdjacent(predecessor, *next, source))
                break;

            predecessor = *next;
        }

        return predecessor.nextNamedSibling()
            | fn::filter(ts::notType(kComment, kAccessSpecifier))
            | fn::filter([&](ts::Node const& next) { return isAdjacent(predecessor, next, source); });
    };

    // A comment inside a declaration, before its declarator as in `constexpr void /** ... */ swap();`,
    // documents the declaration, as Doxygen reads it.
    auto const enclosing = node.parent() | fn::filter(ts::ofType(kFunctionDefinition, kDeclaration, kFieldDeclaration));

    auto const owner = [&] -> std::optional<SourceRange> {
        if (trailing)
            return trailingOwner() | fn::transform(toRange);

        if (enclosing.has_value())
            return declarationRange(*enclosing);

        return leadingOwner() | fn::transform(toRange);
    }();

    auto scope = commentScope(node, source);
    auto page = docs::extractAuthoredPage(commentText, location, scope);
    if (page.has_value())
        ctx.pages.push_back(std::move(*page));

    auto explicitDocumentation =
        page.has_value() ? std::nullopt : docs::extractExplicitDocumentation(commentText, location, std::move(scope));
    ctx.comments.push_back({
        .location = location,
        .text = std::move(commentText),
        .is_assigned = page.has_value(),
        .ownerLocation = explicitDocumentation || page ? std::nullopt : owner,
        .explicitDocumentation = std::move(explicitDocumentation),
    });

    return {};
}

bool
CommentCommand::isDocComment(std::string_view commentText)
{
    return isDocCommentText(commentText);
}

}  // namespace vibe::detail
