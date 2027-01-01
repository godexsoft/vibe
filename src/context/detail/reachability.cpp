#include "context/detail/reachability.hpp"

#include "context/detail/scope_bindings.hpp"
#include "context/symbol_resolver.hpp"
#include "context/type_identity.hpp"
#include "core/constants.hpp"

#include <algorithm>
#include <cstddef>
#include <format>
#include <functional>
#include <ranges>
#include <string_view>
#include <utility>
#include <vector>

namespace vibe::symbol_resolution::detail {
namespace {

constexpr auto kScopeDelimiter = constants::kNamespaceDelimiter;

/**
 * @brief The ways to divide a name at one of its `::`.
 *
 * @param name A name, qualified or not
 * @return A view of pairs of the text before and after each `::`; it refers to the text of @p name
 */
auto
splits(std::string_view name)
{
    return std::views::iota(0uz, name.size())
        | std::views::filter([name](std::size_t end) { return name.substr(end).starts_with(kScopeDelimiter); })
        | std::views::transform([name](std::size_t end) {
               return std::pair{name.substr(0, end), name.substr(end + kScopeDelimiter.size())};
           });
}

/**
 * @brief Whether @p selector divides into parts that bindings replace and a part that ends a declared name.
 *
 * This ignores what the parts are replaced with, which makes it a cheap first test for `isPlausible`.
 *
 * @param index The declared names and the bindings
 * @param selector The name to divide
 * @return Whether such a division exists
 */
bool
isDivisible(TargetIndex const& index, std::string_view selector)
{
    selector = withoutLeadingDelimiter(selector);
    auto const hash = std::hash<std::string_view>{}(selector);

    return index.nameSuffixes.contains(hash)
        || index.rewrites.contains(hash)
        || std::ranges::any_of(splits(selector), [&](auto const& split) {
               auto const& [replaced, rest] = split;
               return index.rewrites.contains(std::hash<std::string_view>{}(replaced)) && isDivisible(index, rest);
           });
}

/**
 * @brief Whether any sequence of bindings, the first followed at @p depth, could turn @p selector into a declared name.
 *
 * A binding replaces a prefix, which ends its scope or the name it introduces, or puts a namespace in front. What
 * follows the prefix stays. So the selector must end a declared name, or still be plausible after a replacement; that
 * more may be put in front never matters, because a plausible name has only plausible endings. A false answer is
 * certain.
 *
 * @param index The declared names and the bindings
 * @param selector The name to look up
 * @param depth The number of bindings followed so far
 * @return Whether the lookup can succeed
 */
bool
isPlausible(TargetIndex const& index, std::string_view selector, std::size_t depth)
{
    if (!isDivisible(index, selector))
        return false;

    selector = withoutLeadingDelimiter(selector);
    auto const hash = std::hash<std::string_view>{};
    if (index.nameSuffixes.contains(hash(selector)))
        return true;

    auto const isPlausibleAfter = [&](std::string_view replaced, auto const& accept) {
        auto const rewrites = index.rewrites.find(hash(replaced));

        return rewrites != index.rewrites.end()
            && std::ranges::any_of(rewrites->second, [&](BindingRewrite const& rewrite) {
                   return depth < (rewrite.isDirective ? kMaxDirectiveDepth : kMaxBindingDepth) && accept(rewrite);
               });
    };

    return isPlausibleAfter(
               selector,
               [&](BindingRewrite const& rewrite) {
                   return rewrite.introducesName && isPlausible(index, rewrite.target, depth + 1);
               }
           )
        || std::ranges::any_of(splits(selector), [&](auto const& split) {
               auto const& [replaced, rest] = split;

               return isPlausibleAfter(replaced, [&](BindingRewrite const& rewrite) {
                   return isPlausible(index, std::format("{}{}{}", rewrite.target, kScopeDelimiter, rest), depth + 1);
               });
           });
}

}  // namespace

Reachability::Reachability(TargetIndex const& index)
    : index_(index)
{
}

bool
Reachability::contains(std::string_view selector, std::string_view scope, std::size_t depth)
{
    if (selector.empty())
        return true;  // An invalid selector is an answer of its own.

    // Bindings only rewrite what precedes the last component, unless one introduces that component.
    auto const last = lastSpelledComponent(selector);
    if (!index_.lastComponents.contains(last) && !index_.scopes.byName.contains(last))
        return false;

    if (!isPlausible(index_, selector, depth))
        return false;

    auto key = std::format("{}{}{}{}{}", selector, '\0', scope, '\0', depth);
    if (auto const known = known_.find(key); known != known_.end())
        return known->second;

    auto const reachable = isDeclared(selector, scope)
        || (depth < kMaxBindingDepth
            && isReachableThrough(bindingsFor(index_.scopes, selector), selector, scope, depth))
        || (depth < kMaxDirectiveDepth && isReachableThrough(index_.scopes.distinctDirectives, selector, scope, depth));
    known_.emplace(std::move(key), reachable);

    return reachable;
}

bool
Reachability::isDeclared(std::string_view selector, std::string_view scope) const
{
    auto const isIndexed = [&](std::string_view name) {
        return std::ranges::any_of(index_.names | std::views::values, [&](NameIndex const& names) {
            return names.contains(name);
        });
    };
    if (isIndexed(selector))
        return true;

    if (selector.starts_with(kScopeDelimiter))
        return false;

    return std::ranges::any_of(type_identity::enclosingScopes(scope), [&](std::string_view enclosing) {
        return isIndexed(std::format("{}{}{}", enclosing, kScopeDelimiter, selector));
    });
}

bool
Reachability::isReachableThrough(
    std::vector<std::size_t> const& positions,
    std::string_view selector,
    std::string_view scope,
    std::size_t depth
)
{
    return std::ranges::any_of(positions, [&](std::size_t position) {
        auto const& binding = index_.scopes.bindings[position];
        auto const target = bindingTarget(index_, binding, selector, scope);

        return target.has_value() && contains(*target, binding.scope, depth + 1);
    });
}

}  // namespace vibe::symbol_resolution::detail
