#pragma once

#include <tree_sitter/api.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

/**
 * @brief C++ wrappers for the Tree-sitter C API.
 *
 * Provides typed nodes, source positions, parsers, trees, and query interfaces for Vibe.
 * Traversal and query pipelines are in @ref util/treesitter_views.hpp.
 */
namespace ts {
namespace detail {

inline constexpr auto kEmptyNodeText = "";

}  // namespace detail

/**
 * @brief A non-owning handle to a statically linked grammar.
 * @ingroup vibe_treesitter
 */
class Language {
public:
    /**
     * @brief Wraps a grammar returned by a `tree_sitter_*()` function.
     *
     * @param language The grammar; it must outlive the handle
     */
    explicit Language(TSLanguage const* language)
        : language_(language)
    {
    }

    /**
     * @brief Returns the underlying grammar.
     *
     * @return The Tree-sitter language pointer
     */
    [[nodiscard]] TSLanguage const*
    raw() const
    {
        return language_;
    }

    /**
     * @brief Looks up the id of a field such as `declarator`.
     *
     * @param name The field name
     * @return The field id, or 0 if the grammar has no such field
     */
    [[nodiscard]] TSFieldId
    fieldId(std::string_view name) const
    {
        return ts_language_field_id_for_name(language_, name.data(), static_cast<uint32_t>(name.length()));
    }

    bool
    operator==(Language const& other) const = default;

private:
    TSLanguage const* language_;
};

/**
 * @brief A row and column in a source file, both 0-based as reported by Tree-sitter.
 */
struct Point {
    /**
     * @brief The 0-based row.
     */
    uint32_t row;

    /**
     * @brief The 0-based column, counted in bytes.
     */
    uint32_t column;

    /**
     * @brief Creates the point at the start of the source.
     */
    Point()
        : row(0)
        , column(0)
    {
    }

    /**
     * @brief Creates a point at a row and column.
     *
     * @param row The 0-based row
     * @param column The 0-based column, counted in bytes
     */
    Point(uint32_t row, uint32_t column)
        : row(row)
        , column(column)
    {
    }

    /**
     * @brief Converts a Tree-sitter point.
     *
     * @param point The point to convert
     */
    explicit Point(TSPoint point)
        : row(point.row)
        , column(point.column)
    {
    }

    /**
     * @brief Converts the point back to Tree-sitter's representation.
     *
     * @return The equivalent Tree-sitter point
     */
    [[nodiscard]] TSPoint
    raw() const
    {
        return {.row = row, .column = column};
    }

    auto
    operator<=>(Point const& other) const = default;
};

/**
 * @brief A syntax node of a parsed tree.
 *
 * Nodes are small values that refer into their tree, which must outlive them. Navigation that may find
 * nothing returns `std::optional<Node>`; traversals over many nodes are in @ref util/treesitter_views.hpp.
 * @ingroup vibe_treesitter
 */
class Node {
public:
    /**
     * @brief Creates a null node.
     */
    Node()
        : node_(TSNode{})
    {
    }

    /**
     * @brief Wraps a Tree-sitter node.
     *
     * @param node The node to wrap
     */
    explicit Node(TSNode node)
        : node_(node)
    {
    }

    /**
     * @brief Returns the underlying Tree-sitter node.
     *
     * @return The wrapped node
     */
    [[nodiscard]] TSNode
    raw() const
    {
        return node_;
    }

    /**
     * @brief Compares two nodes for identity within the same tree.
     *
     * @param other The node to compare with
     * @return Whether both refer to the same node
     */
    bool
    operator==(Node const& other) const
    {
        return ts_node_eq(node_, other.node_);
    }

    /**
     * @brief Returns where the node starts.
     *
     * @return The byte offset of the first byte of the node
     */
    [[nodiscard]] uint32_t
    startByte() const
    {
        return ts_node_start_byte(node_);
    }

    /**
     * @brief Returns where the node ends.
     *
     * @return The byte offset just past the node
     */
    [[nodiscard]] uint32_t
    endByte() const
    {
        return ts_node_end_byte(node_);
    }

    /**
     * @brief Returns the row and column where the node starts.
     *
     * @return The start position
     */
    [[nodiscard]] Point
    startPoint() const
    {
        return Point(ts_node_start_point(node_));
    }

    /**
     * @brief Returns the row and column just past the node.
     *
     * @return The end position
     */
    [[nodiscard]] Point
    endPoint() const
    {
        return Point(ts_node_end_point(node_));
    }

    /**
     * @brief Returns the grammar symbol name, such as `function_definition` or `;`.
     *
     * @return The node type
     */
    [[nodiscard]] std::string_view
    type() const
    {
        return ts_node_type(node_);
    }

    /**
     * @brief Renders the subtree as an S-expression, for debugging.
     *
     * @return The S-expression
     */
    [[nodiscard]] std::string
    string() const
    {
        std::unique_ptr<char, decltype(&std::free)> const str(ts_node_string(node_), std::free);
        return std::string(str.get());
    }

    /**
     * @brief Checks whether the node is the null node.
     *
     * @return Whether the node refers to nothing
     */
    [[nodiscard]] bool
    isNull() const
    {
        return ts_node_is_null(node_);
    }

    /**
     * @brief Checks whether the node is a named grammar rule rather than an anonymous token.
     *
     * @return Whether the node is named
     */
    [[nodiscard]] bool
    isNamed() const
    {
        return ts_node_is_named(node_);
    }

    /**
     * @brief Checks whether the parser inserted the node to recover from an error.
     *
     * @return Whether the node is missing from the source
     */
    [[nodiscard]] bool
    isMissing() const
    {
        return ts_node_is_missing(node_);
    }

    /**
     * @brief Checks whether the subtree contains syntax errors.
     *
     * @return Whether the node or a descendant is an error or missing node
     */
    [[nodiscard]] bool
    hasError() const
    {
        return ts_node_has_error(node_);
    }

    /**
     * @brief Returns the parent node.
     *
     * @return The parent, or nothing for the root
     */
    [[nodiscard]] std::optional<Node>
    parent() const
    {
        return optionalNode(ts_node_parent(node_));
    }

    /**
     * @brief Collects the ancestors in a single search down from the root.
     *
     * Gives the same nodes as calling `parent()` repeatedly, which would search from the root for each of them.
     *
     * @return The parent, grandparent, and so on up to the root; empty for the root
     */
    [[nodiscard]] std::vector<Node>
    ancestors() const
    {
        std::vector<Node> chain;
        auto current = ts_tree_root_node(node_.tree);

        while (not ts_node_is_null(current) && current.id != node_.id) {
            chain.emplace_back(current);
            current = ts_node_child_with_descendant(current, node_);
        }

        std::ranges::reverse(chain);

        return chain;
    }

    /**
     * @brief Returns a child, counting anonymous tokens.
     *
     * @param index The 0-based child index
     * @return The child, or nothing if the index is out of range
     */
    [[nodiscard]] std::optional<Node>
    child(std::size_t index) const
    {
        if (!std::in_range<uint32_t>(index))
            return std::nullopt;

        return optionalNode(ts_node_child(node_, static_cast<uint32_t>(index)));
    }

    /**
     * @brief Returns a named child.
     *
     * @param index The 0-based index among named children
     * @return The child, or nothing if the index is out of range
     */
    [[nodiscard]] std::optional<Node>
    namedChild(std::size_t index) const
    {
        if (!std::in_range<uint32_t>(index))
            return std::nullopt;

        return optionalNode(ts_node_named_child(node_, static_cast<uint32_t>(index)));
    }

    /**
     * @brief Counts the children, including anonymous tokens.
     *
     * @return The number of children
     */
    [[nodiscard]] std::size_t
    childCount() const
    {
        return ts_node_child_count(node_);
    }

    /**
     * @brief Counts the named children.
     *
     * @return The number of named children
     */
    [[nodiscard]] std::size_t
    namedChildCount() const
    {
        return ts_node_named_child_count(node_);
    }

    /**
     * @brief Returns the next sibling, including anonymous tokens.
     *
     * @return The sibling, or nothing for the last child
     */
    [[nodiscard]] std::optional<Node>
    nextSibling() const
    {
        return optionalNode(ts_node_next_sibling(node_));
    }

    /**
     * @brief Returns the previous sibling, including anonymous tokens.
     *
     * @return The sibling, or nothing for the first child
     */
    [[nodiscard]] std::optional<Node>
    prevSibling() const
    {
        return optionalNode(ts_node_prev_sibling(node_));
    }

    /**
     * @brief Returns the next named sibling.
     *
     * @return The sibling, or nothing if no named sibling follows
     */
    [[nodiscard]] std::optional<Node>
    nextNamedSibling() const
    {
        return optionalNode(ts_node_next_named_sibling(node_));
    }

    /**
     * @brief Returns the previous named sibling.
     *
     * @return The sibling, or nothing if no named sibling precedes
     */
    [[nodiscard]] std::optional<Node>
    prevNamedSibling() const
    {
        return optionalNode(ts_node_prev_named_sibling(node_));
    }

    /**
     * @brief Returns the first child stored under a grammar field.
     *
     * @param fieldName The field name, such as `declarator`
     * @return The child, or nothing if the field is absent
     */
    [[nodiscard]] std::optional<Node>
    childByFieldName(std::string_view fieldName) const
    {
        return optionalNode(
            ts_node_child_by_field_name(node_, fieldName.data(), static_cast<uint32_t>(fieldName.length()))
        );
    }

    /**
     * @brief Returns the grammar symbol id of the node type.
     *
     * @return The symbol id
     */
    [[nodiscard]] TSSymbol
    symbol() const
    {
        return ts_node_symbol(node_);
    }

    /**
     * @brief Returns the grammar the node was parsed with.
     *
     * @return The grammar
     */
    [[nodiscard]] Language
    language() const
    {
        return Language(ts_node_language(node_));
    }

    /**
     * @brief Copies the node's spelling out of the source.
     *
     * @param source The source the tree was parsed from
     * @return The spelled text, or an empty string if the node lies outside @p source
     */
    [[nodiscard]] std::string
    text(std::string_view source) const
    {
        uint32_t const start = startByte();
        uint32_t const end = endByte();

        if (start > source.length() || end > source.length() || start > end)
            return detail::kEmptyNodeText;

        return std::string(source.substr(start, end - start));
    }

private:
    static std::optional<Node>
    optionalNode(TSNode node)
    {
        if (ts_node_is_null(node))
            return std::nullopt;

        return Node(node);
    }

    TSNode node_;
};

}  // namespace ts
