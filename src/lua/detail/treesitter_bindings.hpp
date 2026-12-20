#pragma once

#include "util/treesitter.hpp"
#include "util/treesitter_node.hpp"

#include <sol/forward.hpp>

#include <memory>

namespace vibe::lua::detail {

/**
 * @brief A syntax node as Lua sees it, sharing ownership of the tree it belongs to.
 *
 * A Tree-sitter node points into its tree. Lua frees objects in any order, so every node a spell holds
 * keeps the tree alive itself; a spell can drop the AST and keep using nodes it got from it.
 */
struct LuaNode {
    /**
     * @brief The node.
     */
    ts::Node node;

    /**
     * @brief The tree the node belongs to, kept alive while Lua holds the node.
     */
    std::shared_ptr<ts::Tree const> tree;

    /**
     * @brief Whether two handles refer to the same node.
     *
     * @param other The other handle
     * @return Whether the nodes are equal
     */
    [[nodiscard]] bool
    operator==(LuaNode const& other) const
    {
        return node == other.node;
    }
};

/**
 * @brief Registers the Node, Point, and AST usertypes.
 *
 * @param lua The Lua state
 */
void
registerTreeSitterTypes(sol::state_view lua);

}  // namespace vibe::lua::detail
