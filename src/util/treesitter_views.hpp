#pragma once

#include "util/detail/tree_cursor.hpp"
#include "util/ranges.hpp"
#include "util/treesitter_node.hpp"
#include "util/treesitter_query.hpp"

#include <fn/and_then.hpp>
#include <tree_sitter/api.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <optional>
#include <ranges>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>

// Iterator cursors are engaged whenever an iterator is dereferenced; the end
// sentinel represents a disengaged cursor.
// NOLINTBEGIN(bugprone-unchecked-optional-access)

/**
 * @file
 * @brief Composable Tree-sitter traversal.
 *
 * Node navigation is exposed as lazy views that compose with std::views and the terminals in
 * @ref util/ranges.hpp. Single-step lookups return std::optional<Node> and compose with libfn:
 *
 *     ts::views::namedChildren(body) | std::views::filter(ts::ofType("enumerator"))
 *     node.childByFieldName("declarator") | fn::and_then(ts::field("declarator"))
 *     root | ts::views::captures(query, "lang", "content")
 *
 * Queries match anywhere below the queried node. Use the child views, or QueryOptions::maxStartDepth,
 * when only direct children should match.
 */
namespace ts {
namespace detail {

/**
 * @brief Holds a callable in a view while keeping the view assignable, like std's movable-box.
 */
template <typename T>
class Box {
public:
    Box() = default;

    explicit Box(T value)
        : value_(std::move(value))
    {
    }

    Box(Box const&) = default;
    Box(Box&&) = default;

    Box&
    operator=(Box const& other)
    {
        if (this != &other) {
            if (other.value_.has_value()) {
                value_.emplace(*other.value_);
            } else {
                value_.reset();
            }
        }

        return *this;
    }

    Box&
    operator=(Box&& other) noexcept
    {
        if (this != &other) {
            if (other.value_.has_value()) {
                value_.emplace(std::move(*other.value_));
            } else {
                value_.reset();
            }
        }

        return *this;
    }

    T const&
    operator*() const
    {
        assert(value_.has_value());
        return *value_;
    }

private:
    std::optional<T> value_;
};

template <std::size_t N>
struct TypePredicate {
    std::array<std::string_view, N> types;
    bool accept{};

    bool
    operator()(Node const& node) const
    {
        return (std::ranges::find(types, node.type()) != types.end()) == accept;
    }
};

}  // namespace detail

// --- Predicates and projections ------------------------------------------------------------

/**
 * @brief Matches nodes whose type is one of the given types.
 *
 * @tparam Types Types convertible to std::string_view
 * @param types The accepted node types, such as `identifier`
 * @return A predicate taking a Node
 */
template <std::convertible_to<std::string_view>... Types>
[[nodiscard]] constexpr auto
ofType(Types... types)
{
    return detail::TypePredicate<sizeof...(Types)>{{std::string_view(types)...}, true};
}

/**
 * @brief Matches nodes whose type is none of the given types.
 *
 * @tparam Types Types convertible to std::string_view
 * @param types The rejected node types, such as `comment`
 * @return A predicate taking a Node
 */
template <std::convertible_to<std::string_view>... Types>
[[nodiscard]] constexpr auto
notType(Types... types)
{
    return detail::TypePredicate<sizeof...(Types)>{{std::string_view(types)...}, false};
}

/**
 * @brief Matches named nodes, as opposed to anonymous tokens.
 */
inline constexpr auto isNamed = [](Node const& node) { return node.isNamed(); };

/**
 * @brief Matches nodes the parser inserted to recover from an error.
 */
inline constexpr auto isMissing = [](Node const& node) { return node.isMissing(); };

/**
 * @brief Matches nodes present in the source.
 */
inline constexpr auto notMissing = [](Node const& node) { return not node.isMissing(); };

/**
 * @brief `Node -> optional<Node>`: the parent.
 */
inline constexpr auto parentOf = [](Node const& node) { return node.parent(); };

/**
 * @brief `Node -> optional<Node>`: the next sibling, including anonymous tokens.
 */
inline constexpr auto nextSiblingOf = [](Node const& node) { return node.nextSibling(); };

/**
 * @brief `Node -> optional<Node>`: the previous sibling, including anonymous tokens.
 */
inline constexpr auto prevSiblingOf = [](Node const& node) { return node.prevSibling(); };

/**
 * @brief `Node -> optional<Node>`: the next named sibling.
 */
inline constexpr auto nextNamedSiblingOf = [](Node const& node) { return node.nextNamedSibling(); };

/**
 * @brief `Node -> optional<Node>`: the previous named sibling.
 */
inline constexpr auto prevNamedSiblingOf = [](Node const& node) { return node.prevNamedSibling(); };

/**
 * @brief `Node -> uint32_t`: the byte offset where the node starts.
 */
inline constexpr auto startByteOf = [](Node const& node) { return node.startByte(); };

/**
 * @brief Projects a node to the child stored under a field.
 *
 * @param name The field name, such as `declarator`
 * @return A callable `Node -> optional<Node>`
 */
[[nodiscard]] inline auto
field(std::string_view name)
{
    return [name](Node const& node) { return node.childByFieldName(name); };
}

/**
 * @brief Projects a node to one of its named children.
 *
 * @param index The 0-based index among named children
 * @return A callable `Node -> optional<Node>`
 */
[[nodiscard]] inline auto
namedChildAt(std::size_t index)
{
    return [index](Node const& node) { return node.namedChild(index); };
}

/**
 * @brief Projects a node to a copy of its spelling.
 *
 * @param source The source the tree was parsed from, which must outlive the callable
 * @return A callable `Node -> std::string`
 */
[[nodiscard]] inline auto
textIn(std::string_view source)
{
    return [source](Node const& node) { return node.text(source); };
}

/**
 * @brief Projects a node to a view of its spelling, without copying.
 *
 * @param source The source the tree was parsed from, which must outlive the callable and its results
 * @return A callable `Node -> std::string_view`
 */
[[nodiscard]] inline auto
spellingIn(std::string_view source)
{
    return [source](Node const& node) {
        auto const start = std::min<std::size_t>(node.startByte(), source.size());
        return source.substr(start, std::min<std::size_t>(node.endByte(), source.size()) - start);
    };
}

/**
 * @brief Matches nodes spelled as one of the given strings.
 *
 * @tparam Spellings Types convertible to std::string_view
 * @param source The source the tree was parsed from, which must outlive the callable
 * @param spellings The accepted spellings, such as `const`
 * @return A predicate taking a Node
 */
template <std::convertible_to<std::string_view>... Spellings>
[[nodiscard]] auto
spelledAs(std::string_view source, Spellings... spellings)
{
    return [spelling = spellingIn(source),
            accepted =
                std::array<std::string_view, sizeof...(Spellings)>{std::string_view(spellings)...}](Node const& node) {
        return std::ranges::find(accepted, spelling(node)) != accepted.end();
    };
}

/**
 * @brief Lazy, composable views over syntax trees and query matches.
 */
namespace views {

// --- Children ------------------------------------------------------------------------------

/**
 * @brief The direct children of a node, visited with a tree cursor in O(n).
 */
class ChildrenView : public std::ranges::view_interface<ChildrenView> {
public:
    /**
     * @brief Which children the view yields.
     */
    enum class Filter : std::uint8_t {
        /**
         * @brief Every child, including anonymous tokens.
         */
        All,
        /**
         * @brief Named children only.
         */
        Named,
        /**
         * @brief Children stored under one field.
         */
        Field,
    };

private:
    Node parent_;
    Filter filter_ = Filter::All;
    TSFieldId field_ = 0;

public:
    /**
     * @brief Iterates the children of a ChildrenView.
     */
    class Iterator {
    public:
        /**
         * @brief The iterator is multi-pass.
         */
        using iterator_concept = std::forward_iterator_tag;

        /**
         * @brief The element type.
         */
        using value_type = Node;

        /**
         * @brief The distance type required by the iterator concepts.
         */
        using difference_type = std::ptrdiff_t;

        /**
         * @brief Creates an exhausted iterator.
         */
        Iterator() = default;

        /**
         * @brief Starts iterating at the cursor's current child.
         *
         * @param cursor A cursor positioned at the parent's first child
         * @param filter Which children to yield
         * @param field The field id for Filter::Field
         */
        Iterator(detail::TreeCursor cursor, Filter filter, TSFieldId field)
            : cursor_(std::move(cursor))
            , filter_(filter)
            , field_(field)
        {
            satisfy();
        }

        /**
         * @brief Returns the current element.
         *
         * @return The current node
         */
        Node
        operator*() const
        {
            assert(cursor_.has_value());
            return cursor_->currentNode();
        }

        /**
         * @brief Advances to the next element.
         *
         * @return This iterator
         */
        Iterator&
        operator++()
        {
            assert(cursor_.has_value());
            if (not cursor_->hasMovedToNextSibling())
                cursor_.reset();

            satisfy();

            return *this;
        }

        /**
         * @brief Advances to the next element.
         *
         * @return A copy of the iterator before advancing
         */
        Iterator
        operator++(int)
        {
            auto previous = *this;
            ++*this;

            return previous;
        }

        /**
         * @brief Compares two iterators over the same view.
         *
         * @param lhs The first iterator
         * @param rhs The second iterator
         * @return Whether both are exhausted or positioned at the same node
         */
        friend bool
        operator==(Iterator const& lhs, Iterator const& rhs)
        {
            if (lhs.cursor_.has_value() && rhs.cursor_.has_value())
                return lhs.cursor_->currentNode() == rhs.cursor_->currentNode();

            return lhs.cursor_.has_value() == rhs.cursor_.has_value();
        }

        /**
         * @brief Checks whether the iteration is finished.
         *
         * @param iterator The iterator to check
         * @return Whether no elements remain
         */
        friend bool
        operator==(Iterator const& iterator, std::default_sentinel_t)
        {
            return not iterator.cursor_.has_value();
        }

    private:
        [[nodiscard]] bool
        isAccepted(detail::TreeCursor const& cursor) const
        {
            switch (filter_) {
                case Filter::Named:
                    return cursor.currentNode().isNamed();
                case Filter::Field:
                    return cursor.currentFieldId() == field_;
                case Filter::All:
                    break;
            }

            return true;
        }

        void
        satisfy()
        {
            while (cursor_.has_value() && not isAccepted(*cursor_)) {
                if (not cursor_->hasMovedToNextSibling())
                    cursor_.reset();
            }
        }

    private:
        std::optional<detail::TreeCursor> cursor_;
        Filter filter_ = Filter::All;
        TSFieldId field_ = 0;
    };

    /**
     * @brief Creates an empty view.
     */
    ChildrenView() = default;

    /**
     * @brief Creates a view of a node's children.
     *
     * @param parent The node whose children to visit
     * @param filter Which children to yield
     * @param field The field id for Filter::Field; 0 yields nothing
     */
    ChildrenView(Node parent, Filter filter, TSFieldId field = 0)
        : parent_(parent)
        , filter_(filter)
        , field_(field)
    {
    }

    /**
     * @brief Starts a new iteration.
     *
     * @return An iterator at the first accepted child
     */
    [[nodiscard]] Iterator
    begin() const
    {
        // Field id 0 means the grammar has no such field, so nothing can match.
        if (parent_.isNull() || (filter_ == Filter::Field && field_ == 0))
            return {};

        auto cursor = detail::TreeCursor(parent_);
        if (not cursor.hasMovedToFirstChild())
            return {};

        return Iterator(std::move(cursor), filter_, field_);
    }

    /**
     * @brief Marks the end of the children.
     *
     * @return The sentinel
     */
    [[nodiscard]] static std::default_sentinel_t
    end()
    {
        return {};
    }
};

/**
 * @brief Views all direct children, including anonymous tokens.
 *
 * @param node The parent node
 * @return The children in source order
 */
[[nodiscard]] inline ChildrenView
children(Node const& node)
{
    return {node, ChildrenView::Filter::All};
}

/**
 * @brief Views the named direct children.
 *
 * @param node The parent node
 * @return The named children in source order
 */
[[nodiscard]] inline ChildrenView
namedChildren(Node const& node)
{
    return {node, ChildrenView::Filter::Named};
}

/**
 * @brief Views the direct children stored under a field.
 *
 * @param node The parent node
 * @param name The field name, such as `declarator`
 * @return The children under the field in source order, empty if the grammar has no such field
 */
[[nodiscard]] inline ChildrenView
fieldChildren(Node const& node, std::string_view name)
{
    return {node, ChildrenView::Filter::Field, node.isNull() ? TSFieldId{0} : node.language().fieldId(name)};
}

// --- Chains --------------------------------------------------------------------------------

/**
 * @brief `first, step(first), step(step(first)), ...` until a step yields no node.
 *
 * @tparam Step A callable `Node -> std::optional<Node>`
 */
template <typename Step>
    requires std::regular_invocable<Step const&, Node const&>
    && std::same_as<std::invoke_result_t<Step const&, Node const&>, std::optional<Node>>
class IterateView : public std::ranges::view_interface<IterateView<Step>> {
public:
    /**
     * @brief Iterates the chain of a IterateView.
     */
    class Iterator {
    public:
        /**
         * @brief The iterator is multi-pass.
         */
        using iterator_concept = std::forward_iterator_tag;

        /**
         * @brief The element type.
         */
        using value_type = Node;

        /**
         * @brief The distance type required by the iterator concepts.
         */
        using difference_type = std::ptrdiff_t;

        /**
         * @brief Creates an exhausted iterator.
         */
        Iterator() = default;

        /**
         * @brief Starts iterating at a node.
         *
         * @param current The first node, or nothing for an exhausted iterator
         * @param step The step owned by the view
         */
        Iterator(std::optional<Node> current, Step const* step)
            : current_(current)
            , step_(step)
        {
        }

        /**
         * @brief Returns the current element.
         *
         * @return The current node
         */
        Node
        operator*() const
        {
            assert(current_.has_value());
            return *current_;
        }

        /**
         * @brief Advances to the next element.
         *
         * @return This iterator
         */
        Iterator&
        operator++()
        {
            assert(current_.has_value());
            current_ = std::invoke(*step_, *current_);

            return *this;
        }

        /**
         * @brief Advances to the next element.
         *
         * @return A copy of the iterator before advancing
         */
        Iterator
        operator++(int)
        {
            auto previous = *this;
            ++*this;

            return previous;
        }

        /**
         * @brief Compares two iterators over the same view.
         *
         * @param lhs The first iterator
         * @param rhs The second iterator
         * @return Whether both are exhausted or positioned at the same node
         */
        friend bool
        operator==(Iterator const& lhs, Iterator const& rhs)
        {
            return lhs.current_ == rhs.current_;
        }

        /**
         * @brief Checks whether the iteration is finished.
         *
         * @param iterator The iterator to check
         * @return Whether no elements remain
         */
        friend bool
        operator==(Iterator const& iterator, std::default_sentinel_t)
        {
            return not iterator.current_.has_value();
        }

    private:
        std::optional<Node> current_;
        Step const* step_ = nullptr;
    };

    /**
     * @brief Creates an empty view.
     */
    IterateView() = default;

    /**
     * @brief Creates a chain.
     *
     * @param first The first node, or nothing for an empty chain
     * @param step The callable producing each following node
     */
    IterateView(std::optional<Node> first, Step step)
        : first_(first)
        , step_(std::move(step))
    {
    }

    /**
     * @brief Starts a new iteration.
     *
     * @return An iterator at the first node
     */
    [[nodiscard]] Iterator
    begin() const
    {
        return Iterator(first_, &*step_);
    }

    /**
     * @brief Marks the end of the chain.
     *
     * @return The sentinel
     */
    [[nodiscard]] std::default_sentinel_t
    end() const
    {
        return {};
    }

private:
    std::optional<Node> first_;
    detail::Box<Step> step_;
};

/**
 * @brief Deduces the step type of a chain.
 *
 * @tparam Step The step callable
 */
template <typename Step>
IterateView(std::optional<Node>, Step) -> IterateView<Step>;

/**
 * @brief Views a chain of nodes produced by repeatedly applying a step.
 *
 * @tparam Step A callable `Node -> std::optional<Node>`
 * @param first The first node, or nothing for an empty chain
 * @param step The callable producing each following node
 * @return `first, step(first), ...`, ending when a step yields nothing
 */
template <typename Step>
[[nodiscard]] auto
iterate(std::optional<Node> first, Step step)
{
    return IterateView(first, std::move(step));
}

/**
 * @brief Views the ancestors of a node, nearest first.
 *
 * Tree-sitter nodes do not store their parent, so `Node::parent()` searches down from the root on every call.
 * This collects the whole chain in one such search. Prefer it to calling `parent()` in a loop.
 *
 * @param node The starting node, which is not included
 * @return An owning view of the parent, grandparent, and so on up to the root
 */
[[nodiscard]] inline auto
ancestors(Node const& node)
{
    return std::views::all(node.ancestors());
}

/**
 * @brief Views the following siblings, including anonymous tokens.
 *
 * @param node The starting node, which is not included
 * @return The siblings in source order
 */
[[nodiscard]] inline auto
nextSiblings(Node const& node)
{
    return iterate(node.nextSibling(), nextSiblingOf);
}

/**
 * @brief Views the preceding siblings, including anonymous tokens, nearest first.
 *
 * @param node The starting node, which is not included
 * @return The siblings in reverse source order
 */
[[nodiscard]] inline auto
prevSiblings(Node const& node)
{
    return iterate(node.prevSibling(), prevSiblingOf);
}

/**
 * @brief Views the following named siblings.
 *
 * @param node The starting node, which is not included
 * @return The named siblings in source order
 */
[[nodiscard]] inline auto
nextNamedSiblings(Node const& node)
{
    return iterate(node.nextNamedSibling(), nextNamedSiblingOf);
}

/**
 * @brief Views the preceding named siblings, nearest first.
 *
 * @param node The starting node, which is not included
 * @return The named siblings in reverse source order
 */
[[nodiscard]] inline auto
prevNamedSiblings(Node const& node)
{
    return iterate(node.prevNamedSibling(), prevNamedSiblingOf);
}

// --- Descendants ---------------------------------------------------------------------------

/**
 * @brief A pruning predicate that prunes nothing.
 */
inline constexpr auto descendIntoAll = [](Node const&) { return false; };

/**
 * @brief Preorder traversal of the nodes below a root, excluding the root.
 *
 * Nodes for which @p Prune returns true are visited but their subtrees are skipped.
 *
 * @tparam Prune A predicate taking a Node
 */
template <typename Prune>
    requires std::predicate<Prune const&, Node const&>
class DescendantsView : public std::ranges::view_interface<DescendantsView<Prune>> {
public:
    /**
     * @brief Iterates the descendants of a DescendantsView.
     */
    class Iterator {
    public:
        /**
         * @brief The iterator is multi-pass.
         */
        using iterator_concept = std::forward_iterator_tag;

        /**
         * @brief The element type.
         */
        using value_type = Node;

        /**
         * @brief The distance type required by the iterator concepts.
         */
        using difference_type = std::ptrdiff_t;

        /**
         * @brief Creates an exhausted iterator.
         */
        Iterator() = default;

        /**
         * @brief Starts iterating at the cursor's current node.
         *
         * @param cursor A cursor rooted at the traversal root and positioned at its first child
         * @param prune The pruning predicate owned by the view
         */
        Iterator(detail::TreeCursor cursor, Prune const* prune)
            : cursor_(std::move(cursor))
            , prune_(prune)
        {
        }

        /**
         * @brief Returns the current element.
         *
         * @return The current node
         */
        Node
        operator*() const
        {
            assert(cursor_.has_value());
            return cursor_->currentNode();
        }

        /**
         * @brief Advances to the next element.
         *
         * @return This iterator
         */
        Iterator&
        operator++()
        {
            assert(cursor_.has_value());
            if (not std::invoke(*prune_, cursor_->currentNode()) && cursor_->hasMovedToFirstChild())
                return *this;

            do {
                if (cursor_->hasMovedToNextSibling())
                    return *this;
            } while (cursor_->hasMovedToParent());
            cursor_.reset();

            return *this;
        }

        /**
         * @brief Advances to the next element.
         *
         * @return A copy of the iterator before advancing
         */
        Iterator
        operator++(int)
        {
            auto previous = *this;
            ++*this;

            return previous;
        }

        /**
         * @brief Compares two iterators over the same view.
         *
         * @param lhs The first iterator
         * @param rhs The second iterator
         * @return Whether both are exhausted or positioned at the same node
         */
        friend bool
        operator==(Iterator const& lhs, Iterator const& rhs)
        {
            if (lhs.cursor_.has_value() && rhs.cursor_.has_value())
                return lhs.cursor_->currentNode() == rhs.cursor_->currentNode();

            return lhs.cursor_.has_value() == rhs.cursor_.has_value();
        }

        /**
         * @brief Checks whether the iteration is finished.
         *
         * @param iterator The iterator to check
         * @return Whether no elements remain
         */
        friend bool
        operator==(Iterator const& iterator, std::default_sentinel_t)
        {
            return not iterator.cursor_.has_value();
        }

    private:
        std::optional<detail::TreeCursor> cursor_;
        Prune const* prune_ = nullptr;
    };

    /**
     * @brief Creates an empty view.
     */
    DescendantsView() = default;

    /**
     * @brief Creates a traversal.
     *
     * @param root The node whose descendants to visit
     * @param prune The predicate selecting nodes whose subtrees are skipped
     */
    DescendantsView(Node root, Prune prune)
        : root_(root)
        , prune_(std::move(prune))
    {
    }

    /**
     * @brief Starts a new traversal.
     *
     * @return An iterator at the root's first child
     */
    [[nodiscard]] Iterator
    begin() const
    {
        if (root_.isNull())
            return {};

        auto cursor = detail::TreeCursor(root_);
        if (not cursor.hasMovedToFirstChild())
            return {};

        return Iterator(std::move(cursor), &*prune_);
    }

    /**
     * @brief Marks the end of the traversal.
     *
     * @return The sentinel
     */
    [[nodiscard]] std::default_sentinel_t
    end() const
    {
        return {};
    }

private:
    Node root_;
    detail::Box<Prune> prune_;
};

/**
 * @brief Views every node below a root in source order.
 *
 * @param root The traversal root, which is not included
 * @return The descendants in preorder
 */
[[nodiscard]] inline auto
descendants(Node const& root)
{
    return DescendantsView(root, descendIntoAll);
}

/**
 * @brief Views the nodes below a root in source order, skipping pruned subtrees.
 *
 * @tparam Prune A predicate taking a Node
 * @param root The traversal root, which is not included
 * @param prune Selects nodes that are visited but not descended into
 * @return The descendants in preorder
 */
template <typename Prune>
[[nodiscard]] auto
descendants(Node const& root, Prune prune)
{
    return DescendantsView(root, std::move(prune));
}

// --- Queries -------------------------------------------------------------------------------

/**
 * @brief The matches of a compiled query below a node. Each begin() runs a fresh cursor.
 */
class MatchesView : public std::ranges::view_interface<MatchesView> {
public:
    /**
     * @brief Iterates the matches of a MatchesView.
     */
    class Iterator {
    public:
        /**
         * @brief Matches can be read only once per execution.
         */
        using iterator_concept = std::input_iterator_tag;

        /**
         * @brief The element type.
         */
        using value_type = QueryMatch;

        /**
         * @brief The distance type required by the iterator concepts.
         */
        using difference_type = std::ptrdiff_t;

        /**
         * @brief Creates an exhausted iterator.
         */
        Iterator() = default;

        /**
         * @brief Takes over an executing cursor and reads its first match.
         *
         * @param cursor A cursor that has started executing the query
         */
        explicit Iterator(QueryCursor cursor)
            : current_(cursor_.emplace(std::move(cursor)).nextMatch())
        {
        }

        Iterator(Iterator&&) = default;
        Iterator&
        operator=(Iterator&&) = default;

        /**
         * @brief Returns the current element.
         *
         * @return The current match
         */
        QueryMatch const&
        operator*() const
        {
            assert(current_.has_value());
            return *current_;
        }

        /**
         * @brief Advances to the next element.
         *
         * @return This iterator
         */
        Iterator&
        operator++()
        {
            assert(cursor_.has_value());
            current_ = cursor_->nextMatch();

            return *this;
        }

        /**
         * @brief Advances to the next element.
         */
        void
        operator++(int)
        {
            ++*this;
        }

        /**
         * @brief Checks whether the iteration is finished.
         *
         * @param iterator The iterator to check
         * @return Whether no elements remain
         */
        friend bool
        operator==(Iterator const& iterator, std::default_sentinel_t)
        {
            return not iterator.current_.has_value();
        }

    private:
        std::optional<QueryCursor> cursor_;
        std::optional<QueryMatch> current_;
    };

    /**
     * @brief Creates an empty view.
     */
    MatchesView() = default;

    /**
     * @brief Creates a view of a query's matches.
     *
     * @param query The query, which must outlive the view
     * @param node The node to search below
     * @param options Limits for each execution
     */
    MatchesView(Query const& query, Node node, QueryOptions options)
        : query_(&query)
        , node_(node)
        , options_(options)
    {
    }

    /**
     * @brief Executes the query from the start.
     *
     * @return An iterator at the first match
     */
    [[nodiscard]] Iterator
    begin() const
    {
        if (node_.isNull())
            return {};

        auto cursor = QueryCursor();
        cursor.exec(*query_, node_, options_);

        return Iterator(std::move(cursor));
    }

    /**
     * @brief Marks the end of the matches.
     *
     * @return The sentinel
     */
    [[nodiscard]] static std::default_sentinel_t
    end()
    {
        return {};
    }

private:
    Query const* query_ = nullptr;
    Node node_;
    QueryOptions options_;
};

}  // namespace views

namespace detail {

/**
 * @brief A `node | adaptor` step that starts a pipeline from a single node.
 */
template <typename F>
struct NodeAdaptor {
    F apply;

    friend auto
    operator|(Node const& node, NodeAdaptor const& adaptor)
    {
        return std::invoke(adaptor.apply, node);
    }
};

template <typename F>
NodeAdaptor(F) -> NodeAdaptor<F>;

template <std::size_t N>
[[nodiscard]] auto
captureIndices(Query const& query, std::array<std::string_view, N> const& names)
{
    std::array<std::optional<uint32_t>, N> indices;
    std::ranges::transform(names, indices.begin(), [&](auto name) { return query.captureIndex(name); });

    return indices;
}

template <std::size_t N>
[[nodiscard]] auto
optionalCaptureTuple(QueryMatch const& match, std::array<std::optional<uint32_t>, N> const& indices)
{
    return [&]<std::size_t... I>(std::index_sequence<I...>) {
        return std::tuple{(indices[I] | fn::and_then([&](uint32_t index) { return match.capture(index); }))...};
    }(std::make_index_sequence<N>{});
}

}  // namespace detail

namespace views {

/**
 * @brief Starts a pipeline over every match of a query below a node, as `node | matches(query)`.
 *
 * @param query The query, which must outlive the pipeline
 * @param options Limits for each execution
 * @return An adaptor applied to a Node with `|`
 */
[[nodiscard]] inline auto
matches(Query const& query, QueryOptions options = {})
{
    return detail::NodeAdaptor{
        [&query, options](Node const& node) { return MatchesView(query, node, options); },
    };
}

/**
 * @brief Starts a pipeline over the named captures of each match, as `node | optionalCaptures(query, names...)`.
 *
 * Each element is a tuple of `std::optional<Node>`, or a single `std::optional<Node>` for one name.
 * Use this for captures under `?` or `*`.
 *
 * @tparam Names Types convertible to std::string_view
 * @param query The query, which must outlive the pipeline
 * @param names The capture names to extract
 * @return An adaptor applied to a Node with `|`
 */
template <std::convertible_to<std::string_view>... Names>
[[nodiscard]] auto
optionalCaptures(Query const& query, Names... names)
{
    auto const indices =
        detail::captureIndices(query, std::array<std::string_view, sizeof...(Names)>{std::string_view(names)...});

    return detail::NodeAdaptor{
        [&query, indices](Node const& node) {
            return MatchesView(query, node, {}) | std::views::transform([indices](QueryMatch const& match) {
                       auto captured = detail::optionalCaptureTuple(match, indices);
                       if constexpr (sizeof...(Names) == 1) {
                           return std::get<0>(std::move(captured));
                       } else {
                           return captured;
                       }
                   });
        },
    };
}

/**
 * @brief Starts a pipeline over the named captures of each match, as `node | captures(query, names...)`.
 *
 * Each element is a tuple of Node, or a single Node for one name. Matches lacking any of the captures are skipped.
 *
 * @tparam Names Types convertible to std::string_view
 * @param query The query, which must outlive the pipeline
 * @param names The capture names to extract
 * @return An adaptor applied to a Node with `|`
 */
template <std::convertible_to<std::string_view>... Names>
[[nodiscard]] auto
captures(Query const& query, Names... names)
{
    auto const indices =
        detail::captureIndices(query, std::array<std::string_view, sizeof...(Names)>{std::string_view(names)...});

    return detail::NodeAdaptor{
        [&query, indices](Node const& node) {
            auto const complete = [indices](QueryMatch const& match) {
                auto captured = detail::optionalCaptureTuple(match, indices);

                return std::apply(
                    [](auto const&... nodes) {
                        if constexpr (sizeof...(Names) == 1) {
                            return (nodes, ...);
                        } else {
                            return (nodes && ...) ? std::optional{std::tuple{*nodes...}} : std::nullopt;
                        }
                    },
                    captured
                );
            };

            return MatchesView(query, node, {}) | vibe::util::ranges::filterMap(complete);
        },
    };
}

}  // namespace views
}  // namespace ts
// NOLINTEND(bugprone-unchecked-optional-access)
