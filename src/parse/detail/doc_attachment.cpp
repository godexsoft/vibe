#include "parse/detail/doc_attachment.hpp"

#include "core/types.hpp"
#include "core/warnings.hpp"
#include "parse/detail/comment.hpp"
#include "parse/detail/doc_extractor.hpp"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cstddef>
#include <format>
#include <optional>
#include <string>
#include <string_view>

namespace vibe::detail {
namespace {

constexpr auto kEmptySourceLog = "Empty source, nothing to parse";
constexpr auto kParsingCommentLog = "Parsing document from comment: {}";
constexpr auto kDocumentSummaryLog =
    "Successfully parsed document with brief: {}, desc: {}, {} params, {} tparams, {} examples";
constexpr auto kYes = "yes";
constexpr auto kNo = "no";

}  // namespace

std::optional<Document>
DocAttachment::documentationFor(Context& ctx, SourceRange const& declaration, Attachment attachment, Position position)
{
    auto matches = [&](Comment const& comment) {
        return comment.ownerLocation.has_value()
            && comment.ownerLocation->start.byte == declaration.start.byte
            && (!comment.is_assigned || attachment == Attachment::Shared);
    };
    auto preceding = std::ranges::upper_bound(ctx.comments, declaration.start.byte, {}, [](Comment const& comment) {
        return comment.location.end.byte;
    });
    while (position != Position::Trailing && preceding != ctx.comments.begin()) {
        auto& comment = *--preceding;
        if (matches(comment)) {
            comment.is_assigned = true;
            return parseDocument(comment.text, comment.location);
        }

        if (!isMemberGroupStart(comment.text))
            break;
    }

    auto const following = std::ranges::lower_bound(ctx.comments, declaration.end.byte, {}, [](Comment const& comment) {
        return comment.location.start.byte;
    });

    // A comment written inside the declaration, before its declarator, is owned by it as well.
    if (position != Position::Trailing) {
        auto const inside = std::ranges::lower_bound(
            ctx.comments, declaration.start.byte, {}, [](Comment const& comment) { return comment.location.start.byte; }
        );
        auto const owned = std::ranges::find_if(inside, following, [&](Comment const& comment) {
            return matches(comment) && !parse::detail::isTrailingDocComment(comment.text);
        });
        if (owned != following) {
            owned->is_assigned = true;
            return parseDocument(owned->text, owned->location);
        }
    }

    if (position != Position::Leading
        && following != ctx.comments.end()
        && matches(*following)
        && parse::detail::isTrailingDocComment(following->text)) {
        following->is_assigned = true;
        return parseDocument(following->text, following->location);
    }

    return std::nullopt;
}

std::optional<Document>
DocAttachment::parseDocument(std::string const& source, SourceRange const& comment)
{
    static constexpr auto kLineEndings = "\r\n";
    static constexpr auto kCannotExtractDocComment =
        "Cannot extract doc comment at {}:{}:{}: parser found no document (starts with '{}')";
    static constexpr auto kMemory = "<memory>";
    constexpr std::size_t kDiagnosticExcerptLength = 80;

    if (source.empty()) {
        spdlog::debug(kEmptySourceLog);
        return std::nullopt;
    }

    spdlog::debug(kParsingCommentLog, source);
    auto doc = parse::detail::extractDocument(source, comment);

    if (doc.has_value()) {
        spdlog::debug(
            kDocumentSummaryLog,
            doc->brief.has_value() ? kYes : kNo,
            doc->description.has_value() ? kYes : kNo,
            doc->params.size(),
            doc->templateParams.size(),
            doc->examples.size()
        );
    } else {
        auto const firstLine = std::string_view(source).substr(0, source.find_first_of(kLineEndings));
        core::warn(
            std::format(
                kCannotExtractDocComment,
                comment.file.empty() ? kMemory : comment.file.string(),
                comment.start.line,
                comment.start.column,
                firstLine.substr(0, kDiagnosticExcerptLength)
            )
        );
    }

    return doc;
}

}  // namespace vibe::detail
