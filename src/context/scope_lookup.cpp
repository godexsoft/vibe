#include "context/scope_lookup.hpp"

#include "context/type_identity.hpp"
#include "core/constants.hpp"
#include "core/types.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <format>
#include <functional>
#include <mutex>
#include <optional>
#include <ranges>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace vibe::scope_lookup {
namespace {

constexpr auto kScopeDelimiter = constants::kNamespaceDelimiter;

// Alias chains and directives that nominate namespaces with their own directives stay short in practice.
constexpr auto kMaxDepth = 3u;

constexpr auto kMaxDirectiveDepth = 2u;

bool
isWithinScope(std::string_view scope, std::string_view parent)
{
    return parent.empty()
        || scope == parent
        || (scope.starts_with(parent) && scope.substr(parent.size()).starts_with(kScopeDelimiter));
}

std::string_view
withoutLeadingDelimiter(std::string_view name)
{
    return name.starts_with(kScopeDelimiter) ? name.substr(kScopeDelimiter.size()) : name;
}

/**
 * @brief The text after a binding's name in @p name, or nothing when @p name does not start with the binding.
 *
 * The binding may be spelled absolutely (`::client::sa`), relative to the global scope (`client::sa`), or, when it
 * is visible, by its own name (`sa`). The rest is empty or starts with `::`.
 */
std::optional<std::string_view>
restAfter(std::string_view name, std::string_view qualified, std::string_view own, bool visible)
{
    auto const relative = withoutLeadingDelimiter(qualified);
    for (auto const spelled : {qualified, relative, visible ? own : std::string_view{}}) {
        if (spelled.empty() || !name.starts_with(spelled))
            continue;

        auto const rest = name.substr(spelled.size());
        if (rest.empty() || rest.starts_with(kScopeDelimiter))
            return rest;
    }

    return std::nullopt;
}

void
appendUnique(std::vector<std::string>& names, std::string name)
{
    if (!std::ranges::contains(names, name))
        names.push_back(std::move(name));
}

}  // namespace

ScopeLookup::ScopeLookup(std::vector<Context::ScopeBinding> const& bindings)
    : bindings_(bindings)
{
    for (auto const [position, binding] : std::views::enumerate(bindings_)) {
        positionsByFile_[binding.location.file.string()].push_back(binding.location.start.byte);
        if (binding.namespaceDirective) {
            directives_.push_back(position);
            nestedScopes_.insert(binding.scope);
        } else if (binding.inlineNamespace) {
            inlineNamespaces_.push_back(position);
            nestedScopes_.insert(binding.scope);
        } else {
            byName_[binding.name].push_back(position);
        }
    }

    for (auto& [file, positions] : positionsByFile_) {
        std::ranges::sort(positions);
        positions.erase(std::ranges::unique(positions).begin(), positions.end());
    }
}

std::vector<std::string>
ScopeLookup::targetsOf(Context::ScopeBinding const& binding, std::string_view rest, unsigned depth) const
{
    // A relative target is looked up from the binding's scope outward, as C++ does; the innermost spelling
    // comes first. A target that is itself bound, such as an alias of an alias, is expanded too.
    std::vector<std::string> targets;
    auto const target = std::format("{}{}", binding.target, rest);
    if (binding.target.starts_with(kScopeDelimiter)) {
        targets.push_back(target);
    } else {
        for (auto scope = std::string_view(binding.scope);; scope = type_identity::enclosingScope(scope)) {
            targets.push_back(std::format("{}{}{}", scope, kScopeDelimiter, target));
            if (scope.empty())
                break;
        }
    }

    auto const limit = binding.namespaceDirective ? kMaxDirectiveDepth : kMaxDepth;
    if (depth + 1 >= limit)
        return targets;

    // Only a candidate inside a scope with directives or inline namespaces, or one that names a bound name, can
    // expand further.
    auto const inNestedScope = [this](std::string_view candidate) {
        for (auto scope = type_identity::enclosingScope(candidate); !scope.empty();
             scope = type_identity::enclosingScope(scope)) {
            if (nestedScopes_.contains(scope))
                return true;
        }

        return false;
    };
    auto const namesBinding = [this](std::string_view candidate) {
        return std::ranges::any_of(type_identity::splitQualified(candidate), [this](std::string_view component) {
            return byName_.contains(component.substr(0, component.find('<')));
        });
    };
    if (!std::ranges::any_of(targets, [&](std::string const& candidate) {
            return inNestedScope(candidate) || namesBinding(candidate);
        }))
        return targets;

    std::array<Expansion, 2> nested;
    auto const at = binding.inlineNamespace ? std::nullopt : std::optional<std::size_t>(binding.location.start.byte);
    collect(target, binding.scope, {.file = binding.location.file, .byte = at}, depth + 1, nested);
    for (auto const& tier : nested) {
        for (auto const& name : tier.declarations | std::views::join)
            appendUnique(targets, name);

        for (auto const& name : tier.directives | std::views::join)
            appendUnique(targets, name);
    }

    return targets;
}

std::vector<ScopeLookup::Contribution> const&
ScopeLookup::contributions(std::string_view name, std::string_view scope, unsigned depth) const
{
    auto key = std::format("{}{}{}{}{}", name, '\0', scope, '\0', depth);
    {
        std::shared_lock const lock(cacheMutex_);
        if (auto const hit = contributionCache_.find(key); hit != contributionCache_.end())
            return hit->second;
    }

    // An alias or using-declaration applies only when the name it introduces is part of the written name.
    std::vector<std::size_t> candidates = inlineNamespaces_;
    candidates.append_range(directives_);
    for (auto const part : type_identity::splitQualified(name)) {
        if (auto const found = byName_.find(part.substr(0, part.find('<'))); found != byName_.end())
            candidates.append_range(found->second);
    }

    std::ranges::sort(candidates);
    auto const duplicates = std::ranges::unique(candidates);
    candidates.erase(duplicates.begin(), duplicates.end());

    std::vector<Contribution> result;
    auto const absolute = name.starts_with(kScopeDelimiter);
    for (auto const index : candidates) {
        auto const& binding = bindings_[index];
        auto const visible = isWithinScope(scope, binding.scope);
        if (binding.namespaceDirective) {
            // `read` through `using namespace api;`, and `a::read` through `namespace a { using namespace b; }`.
            std::vector<std::string> group;
            if (visible && !absolute) {
                for (auto const& target : targetsOf(binding, std::format("{}{}", kScopeDelimiter, name), depth))
                    appendUnique(group, target);
            }

            if (!binding.scope.empty()) {
                auto const prefix = std::format("{}{}", binding.scope, kScopeDelimiter);
                for (std::string_view const spelled : {std::string_view(prefix), withoutLeadingDelimiter(prefix)}) {
                    if (name.starts_with(spelled)) {
                        auto const rest = std::format("{}{}", kScopeDelimiter, name.substr(spelled.size()));
                        for (auto const& target : targetsOf(binding, rest, depth))
                            appendUnique(group, target);
                    }
                }
            }

            if (!group.empty())
                result.push_back({.binding = index, .directive = true, .group = std::move(group)});

            continue;
        }

        if (binding.inlineNamespace) {
            // `api::Widget` finds `api::v1::Widget` through `namespace api { inline namespace v1 {} }`.
            auto const prefix = std::format("{}{}", binding.scope, kScopeDelimiter);
            auto const inside = std::format("{}{}", binding.name, kScopeDelimiter);
            std::optional<std::string_view> rest;
            for (std::string_view const spelled : {std::string_view(prefix), withoutLeadingDelimiter(prefix)}) {
                if (!spelled.empty() && name.starts_with(spelled)) {
                    rest = name.substr(spelled.size());
                    break;
                }
            }

            if (!rest.has_value() && visible && !absolute && !isWithinScope(scope, binding.target))
                rest = name;

            if (rest.has_value() && !rest->starts_with(inside)) {
                result.push_back(
                    {.binding = index, .group = {std::format("{}{}{}", binding.target, kScopeDelimiter, *rest)}}
                );
            }

            continue;
        }

        // Namespace aliases and using-declarations both stand for their target, followed by the rest of the name.
        auto const qualified = std::format("{}{}{}", binding.scope, kScopeDelimiter, binding.name);
        if (auto const rest = restAfter(name, qualified, binding.name, visible))
            result.push_back({.binding = index, .group = targetsOf(binding, *rest, depth)});
    }

    std::unique_lock const lock(cacheMutex_);

    return contributionCache_.try_emplace(std::move(key), std::move(result)).first->second;
}

void
ScopeLookup::collect(
    std::string_view name,
    std::string_view scope,
    Position const& position,
    unsigned depth,
    std::array<Expansion, 2>& result
) const
{
    // Which bindings apply, and in which tier, is the only part that depends on where the name is written.
    auto const& file = position.file.native();
    for (auto const& contribution : contributions(name, scope, depth)) {
        auto const& binding = bindings_[contribution.binding];
        auto const sameFile = binding.location.file.native() == file;
        if (sameFile && position.byte.has_value() && binding.location.start.byte > *position.byte)
            continue;

        auto& expansion = result[sameFile ? 0 : 1];
        auto& groups = contribution.directive ? expansion.directives : expansion.declarations;
        if (!std::ranges::contains(groups, contribution.group))
            groups.push_back(contribution.group);
    }
}

std::array<Expansion, 2>
ScopeLookup::expand(WrittenName name, ScopeName scope, Position const& position) const
{
    return cachedExpansion(name, scope, position);
}

std::array<Expansion, 2> const&
ScopeLookup::cachedExpansion(std::string_view name, std::string_view scope, Position const& position) const
{
    auto const file = position.file.string();
    auto const found = positionsByFile_.find(file);
    auto ordinal = 0uz;
    if (found != positionsByFile_.end()) {
        ordinal = position.byte.has_value()
            ? static_cast<std::size_t>(std::ranges::upper_bound(found->second, *position.byte) - found->second.begin())
            : found->second.size() + 1;
    }

    std::string key(name);
    key += '\0';
    key += scope;
    key += '\0';
    key += file;
    key += '\0';
    key += std::to_string(ordinal);
    {
        std::shared_lock const lock(cacheMutex_);
        if (auto const hit = expansionCache_.find(key); hit != expansionCache_.end())
            return hit->second;
    }

    std::array<Expansion, 2> result;
    if (!bindings_.empty())
        collect(name, scope, position, 0, result);

    std::unique_lock const lock(cacheMutex_);

    return expansionCache_.try_emplace(std::move(key), std::move(result)).first->second;
}

Resolution
ScopeLookup::resolve(
    WrittenName name,
    ScopeName scope,
    Position const& position,
    std::function<bool(std::string const&)> const& exists
) const
{
    auto const& expanded = cachedExpansion(name, scope, position);
    // A using-directive is a fallback after every visible declaration, including declarations from other files.
    for (auto const directives : {false, true}) {
        for (auto const& tier : expanded) {
            auto const& groups = directives ? tier.directives : tier.declarations;
            std::unordered_set<std::string> found;
            for (auto const& group : groups) {
                auto const hit = std::ranges::find_if(group, exists);
                if (hit != group.end())
                    found.insert(*hit);
            }

            if (found.size() > 1)
                return {.ambiguous = true};

            if (found.size() == 1)
                return {.name = *found.begin()};
        }
    }

    return {};
}

}  // namespace vibe::scope_lookup
