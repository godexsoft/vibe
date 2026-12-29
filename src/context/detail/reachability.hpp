#pragma once

#include "context/symbol_resolver.hpp"

#include <cstddef>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace vibe::symbol_resolution::detail {

/**
 * @brief Tells which names one lookup can skip because no path through the bindings reaches a declaration.
 *
 * It ignores what a lookup is for and where bindings are written, so it may accept a name the lookup then fails to
 * find, but never rejects one it could find. That lets it treat repeated directives as one.
 */
class Reachability {
public:
    /**
     * @brief Prepares the answers for one lookup.
     *
     * @param index The declared names and the bindings; it must outlive this object
     */
    explicit Reachability(TargetIndex const& index);

    /**
     * @brief Whether a lookup of a name might find a declaration.
     *
     * @param selector The name to look up
     * @param scope The scope to look it up in
     * @param depth The number of bindings followed so far
     * @return False only when the lookup cannot succeed
     */
    [[nodiscard]] bool
    contains(std::string_view selector, std::string_view scope, std::size_t depth);

private:
    /**
     * @brief Whether a name is declared in a scope or one of the scopes around it.
     *
     * @param selector The name to look up
     * @param scope The scope to start from
     * @return Whether there is a declaration of any kind
     */
    [[nodiscard]] bool
    isDeclared(std::string_view selector, std::string_view scope) const;

    /**
     * @brief Whether following one of some bindings might lead to a declaration.
     *
     * @param positions The positions of the bindings in the index
     * @param selector The name to look up
     * @param scope The scope to look it up in
     * @param depth The number of bindings followed so far
     * @return Whether any of the bindings might lead to a declaration
     */
    [[nodiscard]] bool
    isReachableThrough(
        std::vector<std::size_t> const& positions,
        std::string_view selector,
        std::string_view scope,
        std::size_t depth
    );

    TargetIndex const& index_;
    std::unordered_map<std::string, bool> known_;
};

}  // namespace vibe::symbol_resolution::detail
