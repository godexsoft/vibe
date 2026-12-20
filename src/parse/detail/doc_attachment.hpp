#pragma once

#include "core/types.hpp"

#include <optional>
#include <string>

namespace vibe::detail {

/**
 * @brief Finds the documentation comment for a declaration and parses it.
 */
class DocAttachment {
public:
    /**
     * @brief Whether a comment another declaration already claimed may document this one too.
     *
     * A friend declaration shares its comment with the record's friend list.
     */
    enum class Attachment { Exclusive, Shared };

    /**
     * @brief The side of the declaration a comment may document it from.
     */
    enum class Position { Either, Leading, Trailing };

    static std::optional<Document>
    documentationFor(
        Context& ctx,
        SourceRange const& declaration,
        Attachment attachment = Attachment::Exclusive,
        Position position = Position::Either
    );

private:
    static std::optional<Document>
    parseDocument(std::string const& source, SourceRange const& comment);
};

}  // namespace vibe::detail
