#include "context/detail/binding_lookup.hpp"

#include "context/detail/direct_lookup.hpp"
#include "context/detail/reachability.hpp"
#include "context/detail/scope_bindings.hpp"
#include "context/symbol_resolver.hpp"
#include "core/types.hpp"
#include "util/ranges.hpp"

#include <algorithm>
#include <cstddef>
#include <format>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace vibe::symbol_resolution::detail {

BindingLookup::BindingLookup(
    TargetIndex const& index,
    Reachability& reachability,
    std::optional<DocumentationTarget> kind,
    std::optional<Function> const& signature,
    bool preferRecordName
)
    : index_(index)
    , reachability_(reachability)
    , kind_(kind)
    , signature_(signature)
    , preferRecordName_(preferRecordName)
{
}

Match
BindingLookup::find(std::string_view selector, std::string_view scope, Origin const& origin)
{
    return find(nameAt(selector, scope, 0), origin);
}

BindingLookup::Name&
BindingLookup::nameAt(std::string_view selector, std::string_view scope, std::size_t depth)
{
    auto const [entry, inserted] = names_.try_emplace(std::format("{}{}{}{}{}", selector, '\0', scope, '\0', depth));
    auto& name = entry->second;
    if (!inserted)
        return name;

    name.selector = selector;
    name.scope = scope;
    name.depth = depth;
    name.direct = findNamedDirect(index_, selector, scope, {}, kind_, signature_, preferRecordName_);
    if (name.direct.resolution == Resolution::Invalid || depth == kMaxBindingDepth)
        return name;

    name.positions = bindingsFor(index_.scopes, selector);
    name.declarations = name.positions
        | util::ranges::filterMap([&](std::size_t const& position) {
                            return stepThrough(name, std::span(&position, 1));
                        })
        | std::ranges::to<std::vector>();

    if (name.direct.resolution == Resolution::Missing && depth < kMaxDirectiveDepth) {
        name.directives = index_.scopes.directiveGroups
            | util::ranges::filterMap([&](std::vector<std::size_t> const& repetitions) {
                              return stepThrough(name, repetitions);
                          })
            | std::ranges::to<std::vector>();
    }

    return name;
}

std::optional<BindingLookup::Step>
BindingLookup::stepThrough(Name const& name, std::span<std::size_t const> positions)
{
    auto const& binding = index_.scopes.bindings[positions.front()];
    auto target = bindingTarget(index_, binding, name.selector, name.scope);
    if (!target.has_value() || !reachability_.contains(*target, binding.scope, name.depth + 1))
        return std::nullopt;

    return Step{.positions = positions, .target = std::move(*target)};
}

std::span<std::size_t const>
BindingLookup::writtenIn(Step const& step, std::optional<std::size_t> file) const
{
    if (!file.has_value())
        return {};

    auto const found = std::ranges::equal_range(step.positions, *file, {}, [&](std::size_t position) {
        return index_.scopes.fileIds[position];
    });

    return {found.begin(), found.end()};
}

bool
BindingLookup::isFileRelevant(Name const& name, std::optional<std::size_t> file) const
{
    // The file can also choose between the variables or macros that share a name.
    auto const isWrittenThere = [&](Step const& step) { return !writtenIn(step, file).empty(); };

    return name.direct.resolution == Resolution::Ambiguous
        || std::ranges::any_of(name.declarations, isWrittenThere)
        || std::ranges::any_of(name.directives, isWrittenThere);
}

Match
BindingLookup::find(Name& name, Origin const& origin)
{
    auto const relevant = isFileRelevant(name, origin.fileId) ? origin : Origin{};
    auto const key = std::pair{relevant.fileId, relevant.atByte};
    if (auto const known = name.matches.find(key); known != name.matches.end())
        return known->second;

    auto const match = search(name, relevant);
    name.matches.emplace(key, match);

    return match;
}

Match
BindingLookup::search(Name const& name, Origin const& origin)
{
    auto direct = name.direct;
    if (direct.resolution == Resolution::Ambiguous && origin.file != nullptr) {
        direct = findNamedDirect(index_, name.selector, name.scope, *origin.file, kind_, signature_, preferRecordName_);
    }

    if (direct.resolution == Resolution::Ambiguous
        || direct.resolution == Resolution::Invalid
        || name.depth == kMaxBindingDepth)
        return direct;

    auto match = follow(name, name.declarations, origin, direct);

    // A name declared directly, or imported by declaration, hides names that directives make visible.
    if (match.resolution == Resolution::Missing)
        match = follow(name, name.directives, origin, match);

    return match;
}

Match
BindingLookup::follow(Name const& name, std::vector<Step> const& steps, Origin const& origin, Match resolved)
{
    // Bindings from the referencing file come first. Bindings from other files may belong to unrelated
    // translation units, so they only apply when none of the file's own bindings do.
    auto const isVisible = [&](std::size_t position) {
        return !origin.atByte.has_value() || index_.scopes.bindings[position].location.start.byte <= *origin.atByte;
    };
    auto imported = false;
    for (auto const& step : steps) {
        for (auto const position : writtenIn(step, origin.fileId) | std::views::filter(isVisible)) {
            auto const match = findThrough(position, nameAfter(name, step));
            imported |= match.resolution == Resolution::Found;
            combine(resolved, match);
            if (resolved.resolution == Resolution::Ambiguous)
                return resolved;
        }
    }

    if (imported)
        return resolved;

    for (auto const& step : steps) {
        auto& next = nameAfter(name, step);
        auto shared = false;
        for (auto const position : step.positions) {
            auto const file = index_.scopes.fileIds[position];
            if (file == origin.fileId)
                continue;

            if (!isFileRelevant(next, file) && std::exchange(shared, true))
                continue;

            combine(resolved, findThrough(position, next));
            if (resolved.resolution == Resolution::Ambiguous)
                return resolved;
        }
    }

    return resolved;
}

BindingLookup::Name&
BindingLookup::nameAfter(Name const& name, Step const& step)
{
    return nameAt(step.target, index_.scopes.bindings[step.positions.front()].scope, name.depth + 1);
}

Match
BindingLookup::findThrough(std::size_t position, Name& next)
{
    // A binding sees only what precedes it; an inline namespace sees all its members.
    auto const& binding = index_.scopes.bindings[position];

    return find(
        next,
        {
            .file = &binding.location.file,
            .fileId = index_.scopes.fileIds[position],
            .atByte = binding.inlineNamespace ? std::nullopt : std::optional<std::size_t>(binding.location.start.byte),
        }
    );
}

void
BindingLookup::combine(Match& resolved, Match const& match)
{
    if (match.resolution == Resolution::Missing || match.resolution == Resolution::Invalid)
        return;

    auto const isDifferent = resolved.candidate != nullptr && resolved.candidate != match.candidate;
    resolved = isDifferent ? Match{.resolution = Resolution::Ambiguous} : match;
}

}  // namespace vibe::symbol_resolution::detail
