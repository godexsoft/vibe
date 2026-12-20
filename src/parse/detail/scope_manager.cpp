#include "parse/detail/scope_manager.hpp"

#include "core/constants.hpp"
#include "core/types.hpp"
#include "util/ranges.hpp"

#include <algorithm>
#include <cstddef>
#include <format>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vibe::detail {

namespace ranges = vibe::util::ranges;
namespace {

constexpr auto kEmptyNamespace = "";

/**
 * @brief Spells the named scopes of a stack as a qualified prefix, such as `::ns::Widget`.
 */
std::string
qualifiedPrefix(auto const& scopes)
{
    return scopes
        | std::views::filter([](auto const& scope) { return !scope.name.empty(); })
        | std::views::transform([](auto const& scope) {
               return std::format("{}{}", constants::kNamespaceDelimiter, scope.name);
           })
        | std::views::join
        | std::ranges::to<std::string>();
}

}  // namespace

void
ScopeManager::pushScope(ScopeType type, std::string name, std::size_t start, std::size_t end)
{
    static constexpr auto kPrivate = "private";
    static constexpr auto kPublic = "public";

    std::string access;
    if (type == ScopeType::Class) {
        access = kPrivate;
    } else if (type == ScopeType::Struct || type == ScopeType::Union) {
        access = kPublic;
    }

    scopes_.push_back({
        .type = type,
        .name = std::move(name),
        .start = start,
        .end = end,
        .access = std::move(access),
    });
}

void
ScopeManager::pushAnonymousUnion(SourceRange location)
{
    auto access = currentAccess();
    pushScope(ScopeType::Union, "", location.start.byte, location.end.byte);
    scopes_.back().access = std::move(access);
    scopes_.back().anonymousUnion = std::move(location);
}

std::optional<SourceRange>
ScopeManager::currentAnonymousUnion() const
{
    return scopes_.empty() ? std::nullopt : scopes_.back().anonymousUnion;
}

void
ScopeManager::popScope()
{
    if (!scopes_.empty())
        scopes_.pop_back();
}

void
ScopeManager::exitScopesIfNeeded(std::size_t currentPos)
{
    while (!scopes_.empty() && scopes_.back().end <= currentPos)
        scopes_.pop_back();
}

std::string
ScopeManager::getQualifiedName(std::string const& name) const
{
    auto const qualifiedName = qualifiedPrefix(scopes_);
    return qualifiedName.empty() ? std::format("{}{}", constants::kNamespaceDelimiter, name) : qualifiedName;
}

std::string
ScopeManager::qualify(std::string_view name) const
{
    auto qualified = qualifiedPrefix(scopes_);
    qualified += constants::kNamespaceDelimiter;
    qualified += name;

    return qualified;
}

std::string
ScopeManager::getCurrentNamespace() const
{
    return scopes_                                                                                  //
        | std::views::filter([](auto const& scope) { return scope.type == ScopeType::Namespace; })  //
        | std::views::transform(&ScopeItem::name)                                                   //
        | std::views::join_with(constants::kNamespaceDelimiter)                                     //
        | std::ranges::to<std::string>();
}

std::string
ScopeManager::getQualifiedCurrentNamespace() const
{
    if (auto const cur = getCurrentNamespace(); not cur.empty())
        return std::format("{}{}", constants::kNamespaceDelimiter, cur);

    return kEmptyNamespace;
}

std::optional<std::string>
ScopeManager::getCurrentClass() const
{
    auto const isClass = [](ScopeItem const& scope) {
        return scope.type == ScopeType::Class
            || scope.type == ScopeType::Struct
            || (scope.type == ScopeType::Union && !scope.anonymousUnion.has_value());
    };

    return scopes_
        | std::views::reverse
        | std::views::filter(isClass)
        | std::views::transform(&ScopeItem::name)
        | ranges::first;
}

bool
ScopeManager::isInsideClassOrStruct() const
{
    return std::ranges::any_of(scopes_, [](ScopeItem const& item) {
        return item.type == ScopeType::Class || item.type == ScopeType::Struct;
    });
}

void
ScopeManager::setAccess(std::string access)
{
    if (!scopes_.empty() && !scopes_.back().access.empty())
        scopes_.back().access = std::move(access);
}

std::string
ScopeManager::currentAccess() const
{
    return scopes_.empty() ? std::string{} : scopes_.back().access;
}

std::vector<ScopeManager::ScopeItem> const&
ScopeManager::scopes() const
{
    return scopes_;
}

void
ScopeManager::setMemberGroup(std::size_t declaration, SourceRange group)
{
    memberGroups_.try_emplace(declaration, std::move(group));
}

std::optional<SourceRange>
ScopeManager::memberGroup(std::size_t declaration) const
{
    auto const group = memberGroups_.find(declaration);
    if (group != memberGroups_.end())
        return group->second;

    return std::nullopt;
}

}  // namespace vibe::detail
