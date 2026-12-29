#pragma once

#include "context/symbol_resolver.hpp"
#include "core/types.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vibe::symbol_resolution::detail {

/**
 * @brief How many bindings of any kind one lookup follows in a row, which ends alias cycles.
 */
inline constexpr auto kMaxBindingDepth = 16uz;

/**
 * @brief The depth at which a lookup stops trying using-directives.
 *
 * Directives can nominate each other in cycles, and every level may try all of them.
 */
inline constexpr auto kMaxDirectiveDepth = 4uz;

/**
 * @brief Drops the `::` that makes a name absolute.
 *
 * @param name A name, qualified or not
 * @return The rest of @p name, or all of it when it is not absolute
 */
std::string_view
withoutLeadingDelimiter(std::string_view name);

/**
 * @brief The text after the last `::`, even inside template arguments; prepending a scope never changes it.
 *
 * @param name A name, qualified or not
 * @return The text after the last `::`, or all of @p name when it has none
 */
std::string_view
lastSpelledComponent(std::string_view name);

/**
 * @brief The name that a selector refers to through one binding.
 *
 * @param index The declared names
 * @param binding The binding to follow
 * @param selector The name to look up
 * @param scope The scope the name is looked up from
 * @return The name, or nothing when the binding does not apply
 */
std::optional<std::string>
bindingTarget(
    TargetIndex const& index,
    Context::ScopeBinding const& binding,
    std::string_view selector,
    std::string_view scope
);

/**
 * @brief The bindings other than using-directives that can apply to a name.
 *
 * @param scopes The bindings to choose from
 * @param selector The name to look up
 * @return The positions of the bindings, in context order
 */
std::vector<std::size_t>
bindingsFor(ScopeBindingIndex const& scopes, std::string_view selector);

}  // namespace vibe::symbol_resolution::detail
