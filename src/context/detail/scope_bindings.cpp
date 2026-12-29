#include "context/detail/scope_bindings.hpp"

#include "context/symbol_resolver.hpp"
#include "core/constants.hpp"
#include "core/types.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <format>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

namespace vibe::symbol_resolution::detail {
namespace {

constexpr auto kScopeDelimiter = constants::kNamespaceDelimiter;

bool
isWithinScope(std::string_view scope, std::string_view parent)
{
    return scope == parent
        || (scope.size() > parent.size()
            && scope.starts_with(parent)
            && scope.substr(parent.size()).starts_with(kScopeDelimiter));
}

bool
hasDirectOwner(TargetIndex const& index, std::string_view prefix, std::string_view rest)
{
    auto const separator = rest.find(kScopeDelimiter);
    if (separator == std::string_view::npos)
        return false;

    auto const first = std::format("{}{}", prefix, rest.substr(0, separator));

    return std::ranges::any_of(
        std::array{
            DocumentationTarget::Namespace,
            DocumentationTarget::Record,
            DocumentationTarget::Alias,
        },
        [&](DocumentationTarget ownerKind) {
            auto const names = index.names.find(ownerKind);
            return names != index.names.end() && names->second.contains(first);
        }
    );
}

}  // namespace

std::string_view
withoutLeadingDelimiter(std::string_view name)
{
    return name.starts_with(kScopeDelimiter) ? name.substr(kScopeDelimiter.size()) : name;
}

std::string_view
lastSpelledComponent(std::string_view name)
{
    auto const separator = name.rfind(kScopeDelimiter);
    return separator == std::string_view::npos ? name : name.substr(separator + kScopeDelimiter.size());
}

std::optional<std::string>
bindingTarget(
    TargetIndex const& index,
    Context::ScopeBinding const& binding,
    std::string_view selector,
    std::string_view scope
)
{
    auto const visible = isWithinScope(scope, binding.scope);
    if (binding.namespaceDirective) {
        if (visible && !selector.starts_with(kScopeDelimiter))
            return std::format("{}{}{}", binding.target, kScopeDelimiter, selector);

        // Qualified lookup into a namespace also searches the namespaces it nominates, so `a::read`
        // finds `b::read` through `namespace a { using namespace b; }`.
        auto const prefix = std::format("{}{}", binding.scope, kScopeDelimiter);
        for (std::string_view const spelled : {std::string_view(prefix), withoutLeadingDelimiter(prefix)}) {
            if (!spelled.empty() && selector.starts_with(spelled))
                return std::format("{}{}{}", binding.target, kScopeDelimiter, selector.substr(spelled.size()));
        }

        return std::nullopt;
    }

    auto const qualifiedBinding = std::format("{}{}{}", binding.scope, kScopeDelimiter, binding.name);
    auto const relativeBinding = withoutLeadingDelimiter(qualifiedBinding);
    if (binding.inlineNamespace) {
        auto const prefix = std::format("{}{}", binding.scope, kScopeDelimiter);
        auto const relativePrefix = withoutLeadingDelimiter(prefix);
        auto const alreadyInside = std::format("{}{}", binding.name, kScopeDelimiter);
        for (std::string_view const spelled : {std::string_view(prefix), relativePrefix}) {
            if (!selector.starts_with(spelled))
                continue;

            auto const rest = selector.substr(spelled.size());
            if (rest.starts_with(alreadyInside) || hasDirectOwner(index, prefix, rest))
                return std::nullopt;

            return std::format("{}{}{}", binding.target, kScopeDelimiter, rest);
        }

        if (!visible
            || selector.starts_with(kScopeDelimiter)
            || isWithinScope(scope, binding.target)
            || hasDirectOwner(index, prefix, selector))
            return std::nullopt;

        return std::format("{}{}{}", binding.target, kScopeDelimiter, selector);
    }

    if (binding.namespaceAlias) {
        auto const prefix = std::format("{}{}", binding.name, kScopeDelimiter);
        auto const absolutePrefix = std::format("{}{}", qualifiedBinding, kScopeDelimiter);
        auto const relativePrefix = withoutLeadingDelimiter(absolutePrefix);
        if (selector == qualifiedBinding || selector == relativeBinding || (visible && selector == binding.name))
            return binding.target;

        if (selector.starts_with(absolutePrefix))
            return binding.target + std::string(selector.substr(qualifiedBinding.size()));

        if (selector.starts_with(relativePrefix))
            return binding.target + std::string(selector.substr(relativeBinding.size()));

        if (visible && selector.starts_with(prefix))
            return binding.target + std::string(selector.substr(binding.name.size()));

        return std::nullopt;
    }

    if (selector == qualifiedBinding || selector == relativeBinding || (visible && selector == binding.name))
        return binding.target;

    return std::nullopt;
}

std::vector<std::size_t>
bindingsFor(ScopeBindingIndex const& scopes, std::string_view selector)
{
    // An alias or using-declaration only applies when the name it introduces is part of the selector.
    auto positions = scopes.inlineNamespaces;
    for (auto const component : std::views::split(selector, kScopeDelimiter)) {
        auto const name = std::string_view(component.begin(), component.end());
        if (auto const found = scopes.byName.find(name); found != scopes.byName.end())
            positions.append_range(found->second);
    }

    std::ranges::sort(positions);
    auto const duplicates = std::ranges::unique(positions);
    positions.erase(duplicates.begin(), duplicates.end());

    return positions;
}

}  // namespace vibe::symbol_resolution::detail
