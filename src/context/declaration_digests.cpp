#include "context/declaration_digests.hpp"

#include "context/callable_identity.hpp"
#include "context/detail/declaration_text.hpp"
#include "core/types.hpp"
#include "util/checksum.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <optional>
#include <ranges>
#include <set>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace vibe {
namespace {

// What the type rules look up although the code does not name it: `*it`, `it->x`, `list[0]`, and `for (auto x : list)`.
constexpr std::string_view kDereference = "operator*";

constexpr std::string_view kArrow = "operator->";
constexpr std::string_view kSubscript = "operator[]";
constexpr std::string_view kBegin = "begin";
constexpr auto kUnnamedUses = std::to_array({kDereference, kArrow, kSubscript, kBegin});

bool
isDirective(Context::ScopeBinding const& binding)
{
    return binding.namespaceDirective || binding.inlineNamespace;
}

template <class T>
constexpr bool kIsRecord = requires(T const& declaration) { declaration.record; };

// Calls a visitor with every declaration that code can name.
void
visitDeclarations(Context const& context, auto const& visit)
{
    auto const visitAll = [&](auto&& declarations) {
        std::ranges::for_each(declarations, [&](auto const& declaration) { visit(declaration); });
    };
    visitAll(context.scopeBindings | std::views::filter(std::not_fn(isDirective)));
    visitAll(context.namespaces);
    visitAll(context.classes);
    visitAll(context.structs);
    visitAll(context.unions);
    visitAll(context.concepts);
    visitAll(context.enums);
    visitAll(context.typeAliases);
    visitAll(context.variables);
    visitAll(context.macros);
    visitAll(context.functions | std::views::filter(std::not_fn(callable_identity::isMacroCall)));
    visitAll(context.memberFunctions);
}

}  // namespace

DeclarationDigests::DeclarationDigests(Context const& context)
{
    visitDeclarations(context, [&](auto const& declaration) {
        idOf(detail::lookupName(declaration.name));
        if constexpr (kIsRecord<decltype(declaration)>)
            idOf(declaration.name);

        if (detail::operatorsIn(declaration.name).size() == 1) {
            auto const name = detail::lookupName(declaration.name);
            operators_.emplace(name.substr(detail::kOperator.size()), idOf(name));
        }
    });
    unnamedUses_.append_range(
        kUnnamedUses
        | std::views::filter([&](std::string_view name) { return ids_.contains(name); })
        | std::views::transform([&](std::string_view name) { return idOf(name); })
    );

    // Repeating a declaration, as headers and sources do, adds nothing.
    std::vector<std::unordered_set<std::uint64_t>> known(names_.size());
    visitDeclarations(context, [&](auto const& declaration) {
        auto const hash = util::checksum(detail::declarationText(declaration));
        auto const add = [&](std::size_t id) {
            if (!known[id].insert(hash).second)
                return;

            auto& entry = names_[id];
            entry.digest = util::checksum(std::format("{:x} {:x}", entry.digest, hash));
            entry.references.append_range(idsIn(detail::referencesOf(declaration)));
            if (auto const owner = ownerId(detail::ownerOf(declaration)); owner.has_value())
                entry.references.push_back(*owner);
        };
        add(idOf(detail::lookupName(declaration.name)));
        if constexpr (kIsRecord<decltype(declaration)>)
            add(idOf(declaration.name));
    });
    for (auto const& [name, id] : ids_) {
        auto& entry = names_[id];
        entry.digest = util::checksum(std::format("{} {:x}", name, entry.digest));
        std::ranges::sort(entry.references);
        auto const repeated = std::ranges::unique(entry.references);
        entry.references.erase(repeated.begin(), repeated.end());
    }

    // These change what names mean without being named themselves.
    auto const directives = context.scopeBindings
        | std::views::filter(isDirective)
        | std::views::transform([](auto const& binding) { return std::pair(binding.scope, binding.target); })
        | std::ranges::to<std::set>();
    for (auto const& [scope, target] : directives)
        directives_ = util::checksum(std::format("{:x} {} {}", directives_, scope, target));
}

std::uint64_t
DeclarationDigests::of(std::string_view text) const
{
    std::vector<bool> isReached(names_.size());
    std::vector<std::size_t> pending;
    auto const reach = [&](std::size_t id) {
        if (!isReached[id]) {
            isReached[id] = true;
            pending.push_back(id);
        }
    };
    std::ranges::for_each(unnamedUses_, reach);
    std::ranges::for_each(idsIn(text), reach);

    // A sum does not depend on the order in which the names are reached.
    auto sum = directives_;
    while (!pending.empty()) {
        auto const& name = names_[pending.back()];
        pending.pop_back();
        sum += name.digest;
        std::ranges::for_each(name.references, reach);
    }

    return sum;
}

std::size_t
DeclarationDigests::idOf(std::string_view name)
{
    if (auto const found = ids_.find(name); found != ids_.end())
        return found->second;

    names_.emplace_back();

    return ids_.emplace(name, names_.size() - 1).first->second;
}

std::vector<std::size_t>
DeclarationDigests::idsIn(std::string_view text) const
{
    std::vector<std::size_t> ids;
    for (auto const word : detail::wordsIn(text)) {
        if (auto const found = ids_.find(word); found != ids_.end())
            ids.push_back(found->second);
    }

    for (auto const rest : detail::operatorsIn(text)) {
        // `<` is found in `<=` too, which only adds more.
        ids.append_range(
            operators_
            | std::views::filter([&](auto const& declared) { return rest.starts_with(declared.first); })
            | std::views::values
        );
    }

    return ids;
}

std::optional<std::size_t>
DeclarationDigests::ownerId(std::string_view owner) const
{
    // A specialization may have no declaration of its own.
    auto found = ids_.find(owner);
    if (found == ids_.end())
        found = ids_.find(detail::lookupName(owner));

    return found == ids_.end() ? std::nullopt : std::optional(found->second);
}

}  // namespace vibe
