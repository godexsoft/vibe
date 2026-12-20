#pragma once

#include "util/treesitter_node.hpp"

#include <cstddef>
#include <functional>
#include <unordered_map>

namespace vibe::analysis {

/**
 * @brief Identity of a Tree-sitter node for caches that retain its tree.
 *
 * The opaque address is used only for hashing. Tree-sitter compares the full
 * node identity, including its tree, when keys are compared.
 */
class NodeKey {
public:
    /**
     * @brief Captures a node's identity.
     *
     * @param node The node whose tree outlives the cache
     */
    explicit NodeKey(ts::Node const& node)
        : raw_(node.raw())
    {
    }

    /**
     * @brief Compares nodes using Tree-sitter's identity rule.
     *
     * @param other Another node key
     * @return Whether both keys identify the same node
     */
    [[nodiscard]] bool
    operator==(NodeKey const& other) const
    {
        return ts_node_eq(raw_, other.raw_);
    }

    /**
     * @brief Returns a hash of the opaque node address.
     *
     * @return A hash suitable for an unordered map
     */
    [[nodiscard]] std::size_t
    hash() const
    {
        return std::hash<void const*>{}(raw_.id);
    }

private:
    TSNode raw_;
};

/**
 * @brief Hashes a NodeKey for an unordered map.
 */
struct NodeKeyHash {
    /**
     * @brief Hashes a node key.
     *
     * @param key The key
     * @return The hash
     */
    [[nodiscard]] std::size_t
    operator()(NodeKey const& key) const
    {
        return key.hash();
    }
};

/**
 * @brief A cache indexed by node identity.
 *
 * @tparam Value The cached value type
 */
template <class Value>
using NodeMap = std::unordered_map<NodeKey, Value, NodeKeyHash>;

}  // namespace vibe::analysis
