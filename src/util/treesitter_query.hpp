#pragma once

#include "util/monadic_pipe.hpp"  // IWYU pragma: keep
#include "util/treesitter_node.hpp"

#include <fn/and_then.hpp>
#include <tree_sitter/api.h>

#include <algorithm>
#include <array>
#include <concepts>
#include <cstdint>
#include <expected>
#include <format>
#include <memory>
#include <optional>
#include <ranges>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ts {

/**
 * @brief The category of a query compilation error.
 */
enum class QueryErrorKind {
    /**
     * @brief The pattern is not valid S-expression query syntax.
     */
    Syntax,
    /**
     * @brief The pattern names a node type the grammar does not have.
     */
    NodeType,
    /**
     * @brief The pattern names a field the grammar does not have.
     */
    Field,
    /**
     * @brief A predicate refers to a capture the pattern does not define.
     */
    Capture,
    /**
     * @brief The pattern describes a tree structure the grammar cannot produce.
     */
    Structure,
    /**
     * @brief The grammar is incompatible with the Tree-sitter library.
     */
    Language,
    /**
     * @brief The pattern uses predicates, which Vibe does not evaluate.
     */
    Predicate,
    /**
     * @brief The pattern lacks a capture the caller requires.
     */
    MissingCapture,
};

/**
 * @brief Why a query pattern could not be used, with the byte offset into the pattern source.
 */
struct QueryError {
    /**
     * @brief The category of the problem.
     */
    QueryErrorKind kind;

    /**
     * @brief The byte offset of the problem in the pattern source.
     */
    uint32_t offset{};

    /**
     * @brief A description including the category and offset.
     */
    std::string message;
};

namespace detail {

[[nodiscard]] inline std::string_view
describe(QueryErrorKind kind)
{
    static constexpr auto kSyntaxError = "syntax error";
    static constexpr auto kUnknownNodeType = "unknown node type";
    static constexpr auto kUnknownField = "unknown field";
    static constexpr auto kUnknownCapture = "unknown capture";
    static constexpr auto kImpossiblePatternStructure = "impossible pattern structure";
    static constexpr auto kIncompatibleLanguage = "incompatible language";
    static constexpr auto kPredicatesAreNotSupported = "predicates are not supported";
    static constexpr auto kMissingCapture = "missing capture";
    static constexpr auto kUnknownError = "unknown error";

    switch (kind) {
        case QueryErrorKind::Syntax:
            return kSyntaxError;
        case QueryErrorKind::NodeType:
            return kUnknownNodeType;
        case QueryErrorKind::Field:
            return kUnknownField;
        case QueryErrorKind::Capture:
            return kUnknownCapture;
        case QueryErrorKind::Structure:
            return kImpossiblePatternStructure;
        case QueryErrorKind::Language:
            return kIncompatibleLanguage;
        case QueryErrorKind::Predicate:
            return kPredicatesAreNotSupported;
        case QueryErrorKind::MissingCapture:
            return kMissingCapture;
    }

    return kUnknownError;
}

[[nodiscard]] inline QueryError
queryError(QueryErrorKind kind, uint32_t offset, std::string_view detail = {})
{
    auto message = std::format("Invalid Tree-sitter query: {} at offset {}", describe(kind), offset);
    if (!detail.empty())
        message += std::format(" ({})", detail);

    return {.kind = kind, .offset = offset, .message = std::move(message)};
}

[[nodiscard]] inline QueryErrorKind
errorKind(TSQueryError error)
{
    switch (error) {
        case TSQueryErrorNodeType:
            return QueryErrorKind::NodeType;
        case TSQueryErrorField:
            return QueryErrorKind::Field;
        case TSQueryErrorCapture:
            return QueryErrorKind::Capture;
        case TSQueryErrorStructure:
            return QueryErrorKind::Structure;
        case TSQueryErrorLanguage:
            return QueryErrorKind::Language;
        default:
            return QueryErrorKind::Syntax;
    }
}

}  // namespace detail

/**
 * @brief An immutable compiled query, safe to share across threads.
 *
 * Compilation is expensive, so compile each pattern once and reuse it with many cursors.
 * Tree-sitter leaves predicate evaluation (`#eq?`, `#match?`) to the caller and Vibe does
 * not implement it, so patterns that contain predicates are rejected rather than over-matching.
 * @ingroup vibe_treesitter
 */
class Query {
public:
    Query(Query&&) noexcept = default;
    Query&
    operator=(Query&&) noexcept = default;

    /**
     * @brief Compiles a query pattern.
     *
     * @param language The grammar the pattern is written for
     * @param source The pattern source, in Tree-sitter's S-expression syntax
     * @return The compiled query, or the reason the pattern is invalid or uses predicates
     */
    [[nodiscard]] static std::expected<Query, QueryError>
    compile(Language const& language, std::string_view source)
    {
        uint32_t errorOffset = 0;
        TSQueryError errorType = TSQueryErrorNone;
        auto* raw = ts_query_new(
            language.raw(), source.data(), static_cast<uint32_t>(source.length()), &errorOffset, &errorType
        );
        if (raw == nullptr)
            return std::unexpected(detail::queryError(detail::errorKind(errorType), errorOffset));

        auto query = Query(raw);
        for (auto const pattern : std::views::iota(0u, ts_query_pattern_count(raw))) {
            uint32_t steps = 0;
            ts_query_predicates_for_pattern(raw, pattern, &steps);
            if (steps != 0) {
                return std::unexpected(
                    detail::queryError(QueryErrorKind::Predicate, ts_query_start_byte_for_pattern(raw, pattern))
                );
            }
        }

        return query;
    }

    /**
     * @brief Returns the underlying compiled query.
     *
     * @return The Tree-sitter query
     */
    [[nodiscard]] TSQuery*
    raw() const
    {
        return query_.get();
    }

    /**
     * @brief Returns the name of a capture, such as `name` for `@name`.
     *
     * @param index The capture index reported in a match
     * @return The capture name without the `@`
     */
    [[nodiscard]] std::string_view
    captureName(uint32_t index) const
    {
        uint32_t length = 0;
        char const* name = ts_query_capture_name_for_id(query_.get(), index, &length);

        return std::string_view(name, length);
    }

    /**
     * @brief Looks up the index of a capture by name.
     *
     * @param name The capture name without the `@`
     * @return The capture index, or nothing if the pattern has no such capture
     */
    [[nodiscard]] std::optional<uint32_t>
    captureIndex(std::string_view name) const
    {
        for (auto const index : std::views::iota(0u, ts_query_capture_count(query_.get()))) {
            if (captureName(index) == name)
                return index;
        }

        return std::nullopt;
    }

private:
    explicit Query(TSQuery* query)
        : query_(query, ts_query_delete)
    {
    }

private:
    std::unique_ptr<TSQuery, decltype(&ts_query_delete)> query_;
};

/**
 * @brief Returns a step for `fn::and_then` that rejects a query lacking any of the named captures.
 *
 * @tparam Names Types convertible to std::string_view
 * @param names The capture names the query must define
 * @return A callable taking a Query by rvalue and returning it, or a MissingCapture error
 */
template <std::convertible_to<std::string_view>... Names>
[[nodiscard]] auto
requireCaptures(Names... names)
{
    return [required = std::array<std::string_view, sizeof...(Names)>{std::string_view(names)...}](
               Query&& query
           ) -> std::expected<Query, QueryError> {
        auto const missing =
            std::ranges::find_if(required, [&](auto name) { return not query.captureIndex(name).has_value(); });
        if (missing != required.end())
            return std::unexpected(detail::queryError(QueryErrorKind::MissingCapture, 0, *missing));

        return std::move(query);
    };
}

/**
 * @brief Compiles a pattern that is a program constant and must be valid.
 *
 * Intended for function-local statics so each pattern is compiled once per process.
 * An invalid constant pattern is a programming error and throws std::logic_error.
 *
 * @tparam Names Types convertible to std::string_view
 * @param language The grammar the pattern is written for
 * @param source The pattern source
 * @param captures The capture names the pattern must define
 * @return The compiled query
 */
template <std::convertible_to<std::string_view>... Names>
[[nodiscard]] Query
staticQuery(Language const& language, std::string_view source, Names... captures)
{
    auto query = Query::compile(language, source) | fn::and_then(requireCaptures(captures...));
    if (not query.has_value())
        throw std::logic_error(std::format("{} in '{}'", query.error().message, source));

    return std::move(query).value();
}

/**
 * @brief A node captured by a query match.
 */
struct QueryCapture {
    /**
     * @brief The captured node.
     */
    Node node;

    /**
     * @brief The index of the capture name in the query.
     */
    uint32_t index{};
};

/**
 * @brief One match of a query, with the nodes it captured.
 */
class QueryMatch {
public:
    /**
     * @brief Creates a match with no captures.
     */
    QueryMatch() = default;

    /**
     * @brief Copies a match reported by a query cursor.
     *
     * @param match The match, valid only until the cursor advances
     */
    explicit QueryMatch(TSQueryMatch const& match)
        : patternIndex_(match.pattern_index)
    {
        captures_.reserve(match.capture_count);
        for (auto const i : std::views::iota(0u, static_cast<uint32_t>(match.capture_count))) {
            captures_.push_back({.node = Node(match.captures[i].node), .index = match.captures[i].index});
        }
    }

    /**
     * @brief Returns which pattern of the query matched.
     *
     * @return The 0-based pattern index
     */
    [[nodiscard]] uint32_t
    patternIndex() const
    {
        return patternIndex_;
    }

    /**
     * @brief Returns every capture of the match, in capture order.
     *
     * @return The captures; a quantified capture may appear several times
     */
    [[nodiscard]] std::vector<QueryCapture> const&
    captures() const
    {
        return captures_;
    }

    /**
     * @brief Returns the first node captured under an index.
     *
     * @param index The capture index, from Query::captureIndex
     * @return The node, or nothing if the match has no such capture
     */
    [[nodiscard]] std::optional<Node>
    capture(uint32_t index) const
    {
        for (auto const& capture : captures_) {
            if (capture.index == index)
                return capture.node;
        }

        return std::nullopt;
    }

private:
    std::vector<QueryCapture> captures_;
    uint32_t patternIndex_{};
};

/**
 * @brief Limits applied to a query execution.
 */
struct QueryOptions {
    /**
     * @brief Only start matches at nodes at most this deep below the queried node, where 0 is the node itself.
     */
    std::optional<uint32_t> maxStartDepth;

    /**
     * @brief The maximum number of matches the cursor tracks in progress at once.
     */
    std::optional<uint32_t> matchLimit;
};

/**
 * @brief Executes a compiled query over a node and yields its matches one at a time.
 * @ingroup vibe_treesitter
 */
class QueryCursor {
public:
    /**
     * @brief Creates a cursor that is not yet executing a query.
     */
    QueryCursor()
        : cursor_(ts_query_cursor_new(), ts_query_cursor_delete)
    {
    }

    QueryCursor(QueryCursor&&) noexcept = default;
    QueryCursor&
    operator=(QueryCursor&&) noexcept = default;

    /**
     * @brief Starts executing a query, replacing any previous execution.
     *
     * @param query The query, which must outlive the execution
     * @param node The node to search below
     * @param options Limits for this execution
     */
    void
    exec(Query const& query, Node const& node, QueryOptions const& options = {})
    {
        if (options.maxStartDepth.has_value())
            ts_query_cursor_set_max_start_depth(cursor_.get(), *options.maxStartDepth);

        if (options.matchLimit.has_value())
            ts_query_cursor_set_match_limit(cursor_.get(), *options.matchLimit);

        ts_query_cursor_exec(cursor_.get(), query.raw(), node.raw());
    }

    /**
     * @brief Advances to the next match.
     *
     * @return The match, or nothing when the execution is exhausted
     */
    std::optional<QueryMatch>
    nextMatch()
    {
        TSQueryMatch match;
        if (ts_query_cursor_next_match(cursor_.get(), &match))
            return QueryMatch(match);

        return std::nullopt;
    }

private:
    std::unique_ptr<TSQueryCursor, decltype(&ts_query_cursor_delete)> cursor_;
};

}  // namespace ts
