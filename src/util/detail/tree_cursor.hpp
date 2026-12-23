#pragma once

#include "util/treesitter_node.hpp"

#include <tree_sitter/api.h>

#include <cstddef>
#include <vector>

/**
 * @brief Internal Tree-sitter cursor used by the traversal views in @ref util/treesitter_views.hpp.
 */
namespace ts::detail {

/**
 * @brief Released cursors kept per thread so short-lived views reuse their stack allocations.
 */
class CursorPool {
public:
    CursorPool() = default;
    CursorPool(CursorPool const&) = delete;
    CursorPool&
    operator=(CursorPool const&) = delete;

    ~CursorPool()
    {
        for (auto& cursor : cursors_)
            ts_tree_cursor_delete(&cursor);
    }

    static CursorPool&
    local()
    {
        thread_local CursorPool pool;
        return pool;
    }

    TSTreeCursor
    acquire(Node const& node)
    {
        if (cursors_.empty())
            return ts_tree_cursor_new(node.raw());

        auto cursor = cursors_.back();
        cursors_.pop_back();
        ts_tree_cursor_reset(&cursor, node.raw());

        return cursor;
    }

    TSTreeCursor
    acquire(TSTreeCursor const& source)
    {
        if (cursors_.empty())
            return ts_tree_cursor_copy(&source);

        auto cursor = cursors_.back();
        cursors_.pop_back();
        ts_tree_cursor_reset_to(&cursor, &source);

        return cursor;
    }

    void
    release(TSTreeCursor& cursor)
    {
        if (cursors_.size() < kCapacity) {
            cursors_.push_back(cursor);
        } else {
            ts_tree_cursor_delete(&cursor);
        }
    }

private:
    static constexpr auto kCapacity = 32uz;
    std::vector<TSTreeCursor> cursors_;
};

/**
 * @brief An owning, copyable tree cursor rooted at the node it was created from.
 */
class TreeCursor {
public:
    explicit TreeCursor(Node const& node)
        : cursor_(CursorPool::local().acquire(node))
    {
    }

    TreeCursor(TreeCursor const& other)
        : cursor_(CursorPool::local().acquire(other.cursor_))
    {
    }

    TreeCursor&
    operator=(TreeCursor const& other)
    {
        if (this != &other) {
            if (owned_) {
                ts_tree_cursor_reset_to(&cursor_, &other.cursor_);
            } else {
                cursor_ = CursorPool::local().acquire(other.cursor_);
                owned_ = true;
            }
        }

        return *this;
    }

    TreeCursor(TreeCursor&& other) noexcept
        : cursor_(other.cursor_)
        , owned_(other.owned_)
    {
        other.owned_ = false;
    }

    TreeCursor&
    operator=(TreeCursor&& other) noexcept
    {
        if (this != &other) {
            release();
            cursor_ = other.cursor_;
            owned_ = other.owned_;
            other.owned_ = false;
        }

        return *this;
    }

    ~TreeCursor()
    {
        release();
    }

    [[nodiscard]] Node
    currentNode() const
    {
        return Node(ts_tree_cursor_current_node(&cursor_));
    }

    [[nodiscard]] TSFieldId
    currentFieldId() const
    {
        return ts_tree_cursor_current_field_id(&cursor_);
    }

    /**
     * @brief Moves the cursor to the parent of the current node.
     *
     * @return Whether the cursor moved; it stays in place at the root
     */
    bool
    hasMovedToParent()
    {
        return ts_tree_cursor_goto_parent(&cursor_);
    }

    /**
     * @brief Moves the cursor to the first child of the current node.
     *
     * @return Whether the cursor moved; it stays in place when the node has no children
     */
    bool
    hasMovedToFirstChild()
    {
        return ts_tree_cursor_goto_first_child(&cursor_);
    }

    /**
     * @brief Moves the cursor to the next sibling of the current node.
     *
     * @return Whether the cursor moved; it stays in place at the last sibling
     */
    bool
    hasMovedToNextSibling()
    {
        return ts_tree_cursor_goto_next_sibling(&cursor_);
    }

private:
    void
    release()
    {
        if (owned_)
            CursorPool::local().release(cursor_);

        owned_ = false;
    }

private:
    TSTreeCursor cursor_;
    bool owned_ = true;
};

}  // namespace ts::detail
