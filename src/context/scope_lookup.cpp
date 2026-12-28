#include "context/scope_lookup.hpp"

#include "context/type_identity.hpp"
#include "core/constants.hpp"
#include "core/types.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <format>
#include <memory>
#include <mutex>
#include <optional>
#include <ranges>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace vibe::scope_lookup {
namespace {

constexpr auto kScopeDelimiter = constants::kNamespaceDelimiter;

/**
 * @brief How many aliases, using-declarations, or inline namespaces one name is followed through.
 *
 * Chains such as an alias of an alias stay short in practice, and the limit ends cycles.
 */
constexpr auto kMaxDepth = 3u;

/**
 * @brief How many using-directives one name is followed through.
 *
 * Lower than `kMaxDepth`, since every directive visible at a level multiplies the names to try.
 */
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

ScopeLookup::ScopeLookup(std::vector<Context::ScopeBinding> const& bindings, NamePredicate known)
    : bindings_(bindings)
    , known_(std::move(known))
{
    std::vector<std::vector<std::size_t>> repeated;
    std::unordered_map<std::string, std::size_t> directives;
    fileOfBinding_.reserve(bindings_.size());
    for (auto const [position, binding] : std::views::enumerate(bindings_)) {
        auto const file = binding.location.file.string();
        fileOfBinding_.push_back(fileIds_.try_emplace(file, fileIds_.size()).first->second);
        positionsByFile_[file].push_back(binding.location.start.byte);
        if (binding.namespaceDirective) {
            auto key = std::format("{}{}{}", binding.scope, '\0', binding.target);
            auto const [entry, inserted] = directives.try_emplace(std::move(key), repeated.size());
            if (inserted)
                repeated.emplace_back();

            repeated[entry->second].push_back(position);
            nestedScopes_.insert(binding.scope);
        } else if (binding.inlineNamespace) {
            inlineNamespaces_.push_back(position);
            nestedScopes_.insert(binding.scope);
        } else {
            byName_[binding.name].push_back(position);
        }
    }

    for (auto& positions : repeated) {
        auto const first = positions.front();
        directives_.push_back({.binding = first, .sites = sitesOf(std::move(positions))});
    }

    for (auto& [file, positions] : positionsByFile_) {
        std::ranges::sort(positions);
        positions.erase(std::ranges::unique(positions).begin(), positions.end());
    }
}

void
ScopeLookup::clearCache()
{
    std::unique_lock const lock(cacheMutex_);
    expansionCache_.clear();
    contributionCache_.clear();
}

std::shared_ptr<ScopeLookup::Sites const>
ScopeLookup::sitesOf(std::vector<std::size_t> bindings) const
{
    // The bindings arrive in context order, which decides which of them comes first.
    auto sites = std::make_shared<Sites>();
    sites->first = bindings.front();
    auto const firstFile = fileOfBinding_[sites->first];
    auto const elsewhere =
        std::ranges::find_if(bindings, [&](std::size_t binding) { return fileOfBinding_[binding] != firstFile; });
    if (elsewhere != bindings.end())
        sites->firstElsewhere = *elsewhere;

    std::ranges::stable_sort(bindings, {}, [this](std::size_t binding) { return fileOfBinding_[binding]; });
    sites->byFile = std::move(bindings);

    return sites;
}

ScopeLookup::Targets
ScopeLookup::targetsOf(Context::ScopeBinding const& binding, std::string_view rest, unsigned depth) const
{
    // A relative target is looked up from the binding's scope outward, as C++ does; the innermost spelling
    // comes first. A target that is itself bound, such as an alias of an alias, is expanded too.
    Targets targets;
    auto const target = std::format("{}{}", binding.target, rest);
    if (binding.target.starts_with(kScopeDelimiter)) {
        targets.spelled.push_back(target);
    } else {
        for (auto const scope : type_identity::enclosingScopes(binding.scope))
            targets.spelled.push_back(std::format("{}{}{}", scope, kScopeDelimiter, target));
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
    if (std::ranges::any_of(targets.spelled, [&](std::string const& candidate) {
            return inNestedScope(candidate) || namesBinding(candidate);
        }))
        targets.nested = &contributions(target, binding.scope, depth + 1);

    return targets;
}

void
ScopeLookup::appendTargets(std::vector<std::string>& group, Targets const& targets, Applicable const& nested) const
{
    for (auto const& name : targets.spelled) {
        if (!known_ || known_(name))
            appendUnique(group, name);
    }

    // Nested groups hold only known names already.
    for (auto const& tier : nested) {
        for (auto const directives : {false, true}) {
            for (auto const* contribution : tier) {
                if (contribution->directive != directives)
                    continue;

                for (auto const& name : contribution->group)
                    appendUnique(group, name);
            }
        }
    }
}

ScopeLookup::Applicable
ScopeLookup::applicableAt(std::vector<Contribution> const& contributions, Position const& position) const
{
    if (contributions.empty())
        return {};

    // Contributions keep the order of the first binding that applies in their tier.
    std::array<std::vector<std::pair<std::size_t, Contribution const*>>, 2> ordered;
    auto const file = fileIds_.find(position.file.string());
    for (auto const& contribution : contributions) {
        auto const& sites = *contribution.sites;
        auto elsewhere = std::optional(sites.first);
        if (file != fileIds_.end()) {
            auto const fileOf = [this](std::size_t binding) { return fileOfBinding_[binding]; };
            auto const here = std::ranges::equal_range(sites.byFile, file->second, {}, fileOf);
            auto const applies = std::ranges::find_if(here, [&](std::size_t binding) {
                return !position.byte.has_value() || bindings_[binding].location.start.byte <= *position.byte;
            });
            if (applies != here.end())
                ordered[0].emplace_back(*applies, &contribution);

            if (fileOf(sites.first) == file->second)
                elsewhere = sites.firstElsewhere;
        }

        if (elsewhere.has_value())
            ordered[1].emplace_back(*elsewhere, &contribution);
    }

    Applicable result;
    for (auto const [tier, entries] : std::views::zip(result, ordered)) {
        std::ranges::stable_sort(entries, {}, [](auto const& entry) { return entry.first; });
        tier.append_range(entries | std::views::values);
    }

    return result;
}

void
ScopeLookup::addDirective(
    Directive const& directive,
    std::string_view name,
    std::string_view scope,
    unsigned depth,
    std::vector<Contribution>& result
) const
{
    // `read` through `using namespace api;`, and `a::read` through `namespace a { using namespace b; }`.
    auto const& binding = bindings_[directive.binding];
    std::vector<Targets> targets;
    if (isWithinScope(scope, binding.scope) && !name.starts_with(kScopeDelimiter))
        targets.push_back(targetsOf(binding, std::format("{}{}", kScopeDelimiter, name), depth));

    auto const qualifiesName = [&](std::string_view spelled) {
        return !spelled.empty()
            && name.starts_with(spelled)
            && name.substr(spelled.size()).starts_with(kScopeDelimiter);
    };
    auto const targetsThrough = [&](std::string_view spelled) {
        return targetsOf(binding, name.substr(spelled.size()), depth);
    };
    std::array const spellings{std::string_view(binding.scope), withoutLeadingDelimiter(binding.scope)};
    targets.append_range(spellings | std::views::filter(qualifiesName) | std::views::transform(targetsThrough));

    if (targets.empty())
        return;

    auto const groupOf = [&](std::vector<Applicable> const& nested) {
        std::vector<std::string> group;
        for (auto const& [target, applicable] : std::views::zip(targets, nested))
            appendTargets(group, target, applicable);

        return group;
    };
    auto const expandsFurther = [](Targets const& target) {
        return target.nested != nullptr && !target.nested->empty();
    };
    if (std::ranges::none_of(targets, expandsFurther)) {
        if (auto group = groupOf(std::vector<Applicable>(targets.size())); !group.empty())
            result.push_back({.sites = directive.sites, .directive = true, .group = std::move(group)});

        return;
    }

    // Each repetition sees the nested bindings from where it is written; most of them see the same ones.
    std::vector<std::pair<std::vector<Applicable>, std::vector<std::size_t>>> variants;
    for (auto const position : directive.sites->byFile) {
        auto const& location = bindings_[position].location;
        auto nested = targets
            | std::views::transform([&](Targets const& target) {
                          return target.nested == nullptr
                              ? Applicable{}
                              : applicableAt(*target.nested, {.file = location.file, .byte = location.start.byte});
                      })
            | std::ranges::to<std::vector>();
        auto variant =
            std::ranges::find(variants, nested, [](auto const& entry) -> auto const& { return entry.first; });
        if (variant == variants.end())
            variant = variants.insert(variants.end(), {std::move(nested), {}});

        variant->second.push_back(position);
    }

    for (auto& [nested, positions] : variants) {
        auto group = groupOf(nested);
        if (group.empty())
            continue;

        std::ranges::sort(positions);
        result.push_back({.sites = sitesOf(std::move(positions)), .directive = true, .group = std::move(group)});
    }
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
    for (auto const part : type_identity::splitQualified(name)) {
        if (auto const found = byName_.find(part.substr(0, part.find('<'))); found != byName_.end())
            candidates.append_range(found->second);
    }

    std::ranges::sort(candidates);
    auto const duplicates = std::ranges::unique(candidates);
    candidates.erase(duplicates.begin(), duplicates.end());

    std::vector<Contribution> result;
    for (auto const& directive : directives_)
        addDirective(directive, name, scope, depth, result);

    auto const add = [&](std::size_t binding, std::vector<std::string> group) {
        if (!group.empty())
            result.push_back({.sites = sitesOf({binding}), .group = std::move(group)});
    };
    auto const absolute = name.starts_with(kScopeDelimiter);
    for (auto const index : candidates) {
        auto const& binding = bindings_[index];
        auto const visible = isWithinScope(scope, binding.scope);
        std::vector<std::string> group;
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
                appendTargets(
                    group, {.spelled = {std::format("{}{}{}", binding.target, kScopeDelimiter, *rest)}}, Applicable{}
                );
                add(index, std::move(group));
            }

            continue;
        }

        // Namespace aliases and using-declarations both stand for their target, followed by the rest of the name.
        auto const qualified = std::format("{}{}{}", binding.scope, kScopeDelimiter, binding.name);
        if (auto const rest = restAfter(name, qualified, binding.name, visible)) {
            auto const targets = targetsOf(binding, *rest, depth);
            auto const nested = targets.nested == nullptr
                ? Applicable{}
                : applicableAt(*targets.nested, {.file = binding.location.file, .byte = binding.location.start.byte});
            appendTargets(group, targets, nested);
            add(index, std::move(group));
        }
    }

    std::unique_lock const lock(cacheMutex_);

    return contributionCache_.try_emplace(std::move(key), std::move(result)).first->second;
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
    if (!bindings_.empty()) {
        auto const applicable = applicableAt(contributions(name, scope, 0), position);
        for (auto const& [expansion, tier] : std::views::zip(result, applicable)) {
            for (auto const* contribution : tier) {
                auto& groups = contribution->directive ? expansion.directives : expansion.declarations;
                if (!std::ranges::contains(groups, contribution->group))
                    groups.push_back(contribution->group);
            }
        }
    }

    std::unique_lock const lock(cacheMutex_);

    return expansionCache_.try_emplace(std::move(key), std::move(result)).first->second;
}

Resolution
ScopeLookup::resolve(WrittenName name, ScopeName scope, Position const& position, NamePredicate const& exists) const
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
