#pragma once

#include "core/types.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ts {

class Node;

}  // namespace ts

/**
 * @brief Internal helpers for extracting documentation from comments.
 *
 * Parses doc comment blocks and turns matched tags and text into documentation records.
 */
namespace vibe::parse::detail {

/**
 * @brief One trimmed line of comment text, with its byte offset, row, and column in the comment.
 */
struct DocumentationLine {
    std::string_view text;
    std::size_t byte;
    std::size_t row;
    std::size_t column;
};

/**
 * @brief A Doxygen command with its arguments, including continuation lines, and the first and last lines it spans.
 */
struct DocumentationCommand {
    std::string_view name;
    DocumentationLine start;
    DocumentationLine end;
    std::string text;
};

/**
 * @brief Holds the parsed Tree-sitter view of a Doxygen comment.
 */
class DocCommentParser {
public:
    explicit DocCommentParser(std::string source);
    ~DocCommentParser();

    [[nodiscard]] ts::Node
    root() const;

    [[nodiscard]] std::string const&
    source() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/**
 * @brief Extracts documentation or an authored page from one parsed comment.
 */
class DocExtractor {
public:
    DocExtractor(std::string const& source, SourceRange const& comment);
    ~DocExtractor();

    std::optional<Document>
    extract(std::vector<DocumentationCopy> copies = {}, bool javadocBrief = false, bool warnOnEmpty = true);

    [[nodiscard]] AuthoredPage
    extractPage(
        DocumentationCommand const& directive,
        std::vector<DocumentationCommand> const& commands,
        std::string_view scope
    ) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

bool
isLineDocComment(std::string_view text);

bool
isTrailingDocComment(std::string_view text);

std::optional<Document>
extractDocument(std::string const& source, SourceRange const& comment);

std::optional<AuthoredPage>
extractAuthoredPage(std::string const& source, SourceRange const& comment, std::string_view scope);

std::optional<ExplicitDocumentation>
extractExplicitDocumentation(std::string const& source, SourceRange const& comment, std::string scope);

}  // namespace vibe::parse::detail
