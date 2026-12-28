#include "context/symbol_resolver.hpp"

#include "context/callable_identity.hpp"
#include "context/detail/symbol_resolver_types.hpp"
#include "context/type_identity.hpp"
#include "core/constants.hpp"
#include "core/types.hpp"
#include "parse/detail/function.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <filesystem>
#include <format>
#include <optional>
#include <ranges>
#include <regex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace vibe::symbol_resolution {
namespace {

constexpr auto kScopeDelimiter = constants::kNamespaceDelimiter;
constexpr auto kTypeParameterKind = "type";

}  // namespace

SourceRange const*
primaryLocation(std::vector<SourceRange> const& locations)
{
    if (locations.empty())
        return nullptr;

    return &*std::ranges::min_element(locations, [](SourceRange const& lhs, SourceRange const& rhs) {
        return lhs.file == rhs.file ? lhs.start.byte < rhs.start.byte : lhs.file < rhs.file;
    });
}

bool
isQualifiedName(std::string_view name)
{
    static std::regex const kPattern(R"((?:::)?[A-Za-z_][A-Za-z_0-9]*(?:::[A-Za-z_][A-Za-z_0-9]*)*)");
    return std::regex_match(name.begin(), name.end(), kPattern);
}

/**
 * @brief The identity key of an overload selector, as if it declared the callable @p qualifiedName.
 */
std::string
selectorIdentity(Function const& selector, std::string_view qualifiedName, TargetIndex const& index)
{
    auto qualifiedSelector = selector;
    qualifiedSelector.name = std::string(qualifiedName);

    return index.types.has_value()
        ? callable_identity::canonicalKey(qualifiedSelector, *index.types)
        : callable_identity::signatureKey(qualifiedSelector);
}

bool
matchesSignature(
    Candidate const& candidate,
    Function const& selector,
    std::string_view qualifiedName,
    std::string const& selectorKey,
    TargetIndex const& index
)
{
    if (candidate.identityKey == selectorKey)
        return true;

    auto const scope = type_identity::enclosingScope(qualifiedName);

    if (candidate.isConst != selector.isConst
        || candidate.qualifiers->isVolatile != selector.qualifiers.isVolatile
        || candidate.qualifiers->refQualifier != selector.qualifiers.refQualifier
        || candidate.qualifiers->isVariadic != selector.qualifiers.isVariadic)
        return false;

    if (selector.qualifiers.isTemplate) {
        if (!candidate.qualifiers->isTemplate
            || !callable_identity::hasSameTemplateShape(*candidate.templateParameters, selector.templateParams))
            return false;
    }

    if (!selector.qualifiers.requiresClauses.empty()
        && candidate.qualifiers->requiresClauses != selector.qualifiers.requiresClauses)
        return false;

    return std::ranges::equal(
        *candidate.parameters, selector.parameters, [&](Parameter const& lhs, Parameter const& rhs) {
            return lhs.type == rhs.type
                || (index.types.has_value()
                    && index.types->parameterType(
                           type_identity::TypeSpelling{lhs.type}, ScopeName{scope}, *candidate.templateParameters
                       )
                        == index.types->parameterType(
                            type_identity::TypeSpelling{rhs.type}, ScopeName{scope}, selector.templateParams
                        ));
        }
    );
}

Match
findNamedDirect(
    TargetIndex const& index,
    std::string_view selector,
    std::string_view scope,
    std::filesystem::path const& file,
    std::optional<DocumentationTarget> kind,
    std::optional<Function> const& signature,
    bool preferRecordName
)
{
    if (selector.empty())
        return {.resolution = Resolution::Invalid};

    auto const absolute = selector.starts_with(kScopeDelimiter);
    if (absolute || kind == DocumentationTarget::Macro)
        scope = {};

    for (;;) {
        auto const parent = type_identity::lastScopeSeparator(scope);
        // A bare injected class name refers to the type, even when constructors share its name.
        if (preferRecordName
            && !kind.has_value()
            && !signature.has_value()
            && parent != std::string_view::npos
            && selector == scope.substr(parent + kScopeDelimiter.size())) {
            if (auto const records = index.names.find(DocumentationTarget::Record); records != index.names.end()) {
                if (auto const record = records->second.find(scope); record != records->second.end())
                    return {.resolution = Resolution::Found, .candidate = &record->second.front()};
            }
        }

        auto const name = absolute ? std::string(selector) : std::format("{}{}{}", scope, kScopeDelimiter, selector);
        std::vector<std::pair<DocumentationTarget, Candidate const*>> matching;
        std::string selectorKey;  // Computed once per name; a key is never empty.
        bool foundName = false;
        for (auto const& [candidateKind, names] : index.names) {
            if ((kind && candidateKind != *kind) || (signature && candidateKind != DocumentationTarget::Function))
                continue;

            auto const macro = candidateKind == DocumentationTarget::Macro;
            if (macro && (absolute || !scope.empty() || selector.contains(kScopeDelimiter)))
                continue;

            auto const found = macro ? names.find(selector) : names.find(name);
            if (found == names.end())
                continue;

            foundName = true;
            if (signature && selectorKey.empty())
                selectorKey = selectorIdentity(*signature, name, index);

            for (auto const& entry : found->second) {
                if (!signature || matchesSignature(entry, *signature, name, selectorKey, index))
                    matching.emplace_back(candidateKind, &entry);

                if (candidateKind == DocumentationTarget::Record
                    || candidateKind == DocumentationTarget::Concept
                    || candidateKind == DocumentationTarget::Enumeration
                    || candidateKind == DocumentationTarget::Namespace)
                    break;  // Multiple declarations of the same named type can occur in a
                            // source-only context.
            }
        }

        if (foundName) {
            if (matching.empty())
                return {.resolution = Resolution::Missing};

            auto const candidateKind = matching.front().first;
            if (matching.size() > 1
                && !file.empty()
                && (candidateKind == DocumentationTarget::Macro || candidateKind == DocumentationTarget::Variable)
                && std::ranges::all_of(matching, [&](auto const& item) { return item.first == candidateKind; })) {
                std::erase_if(matching, [&](auto const& item) {
                    return std::ranges::none_of(*item.second->locations, [&](SourceRange const& location) {
                        return location.file == file;
                    });
                });
            }

            if (matching.size() != 1)
                return {.resolution = Resolution::Ambiguous};

            return {.resolution = Resolution::Found, .candidate = matching.front().second};
        }

        if (parent == std::string_view::npos)
            break;

        scope = scope.substr(0, parent);
    }

    return {.resolution = Resolution::Missing};
}

namespace {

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

std::string_view
withoutLeadingDelimiter(std::string_view name)
{
    return name.starts_with(kScopeDelimiter) ? name.substr(kScopeDelimiter.size()) : name;
}

/**
 * @brief The name @p selector refers to through @p binding when looked up from @p scope, if any.
 */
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

/**
 * @brief Positions of the bindings that can apply to @p selector, in context order.
 */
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

/**
 * @brief How many bindings of any kind one lookup follows in a row, which ends alias cycles.
 */
constexpr auto kMaxBindingDepth = 16u;

/**
 * @brief The depth at which a lookup stops trying using-directives.
 *
 * Directives can nominate each other in cycles, and every level may try all of them.
 */
constexpr auto kMaxDirectiveDepth = 4u;

/**
 * @brief The text after the last `::`, even inside template arguments; prepending a scope never changes it.
 *
 * @param name A name, qualified or not
 * @return The text after the last `::`, or all of @p name when it has none
 */
std::string_view
lastSpelledComponent(std::string_view name)
{
    auto const separator = name.rfind(kScopeDelimiter);
    return separator == std::string_view::npos ? name : name.substr(separator + kScopeDelimiter.size());
}

/**
 * @brief Tells which names one lookup can skip because no path through the bindings reaches a declaration.
 *
 * It ignores what a lookup is for and where bindings are written, so it may accept a name the lookup then fails to
 * find, but never rejects one it could find. That lets it treat repeated directives as one.
 */
class Reachability {
public:
    explicit Reachability(TargetIndex const& index)
        : index_(index)
    {
    }

    [[nodiscard]] bool
    contains(std::string_view selector, std::string_view scope, unsigned depth)
    {
        if (selector.empty())
            return true;  // An invalid selector is an answer of its own.

        // Bindings only rewrite what precedes the last component, unless one introduces that component.
        auto const last = lastSpelledComponent(selector);
        if (!index_.lastComponents.contains(last) && !index_.scopes.byName.contains(last))
            return false;

        auto key = std::format("{}{}{}{}{}", selector, '\0', scope, '\0', depth);
        if (auto const known = known_.find(key); known != known_.end())
            return known->second;

        auto const reachable = isDeclared(selector, scope)
            || (depth < kMaxBindingDepth
                && isReachableThrough(bindingsFor(index_.scopes, selector), selector, scope, depth))
            || (depth < kMaxDirectiveDepth
                && isReachableThrough(index_.scopes.distinctDirectives, selector, scope, depth));
        known_.emplace(std::move(key), reachable);

        return reachable;
    }

private:
    [[nodiscard]] bool
    isDeclared(std::string_view selector, std::string_view scope) const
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

    [[nodiscard]] bool
    isReachableThrough(
        std::vector<std::size_t> const& positions,
        std::string_view selector,
        std::string_view scope,
        unsigned depth
    )
    {
        return std::ranges::any_of(positions, [&](std::size_t position) {
            auto const& binding = index_.scopes.bindings[position];
            auto const target = bindingTarget(index_, binding, selector, scope);

            return target.has_value() && contains(*target, binding.scope, depth + 1);
        });
    }

    TargetIndex const& index_;
    std::unordered_map<std::string, bool> known_;
};

Match
findNamedThroughBindings(
    TargetIndex const& index,
    Reachability& reachability,
    std::string_view selector,
    std::string_view scope,
    std::filesystem::path const& file,
    std::optional<DocumentationTarget> kind,
    std::optional<Function> const& signature,
    bool preferRecordName,
    unsigned depth,
    std::optional<std::size_t> atByte
)
{
    auto direct = findNamedDirect(index, selector, scope, file, kind, signature, preferRecordName);
    if (direct.resolution == Resolution::Ambiguous
        || direct.resolution == Resolution::Invalid
        || depth == kMaxBindingDepth)
        return direct;

    Candidate const* resolved = direct.resolution == Resolution::Found ? direct.candidate : nullptr;
    // Searches bindings and records what they find; returns an ambiguity as soon as one appears.
    auto const search = [&](std::vector<std::size_t> const& positions) -> std::optional<Match> {
        // Bindings from the referencing file come first. Bindings from other files may belong to unrelated
        // translation units, so they only apply when none of the file's own bindings do.
        for (auto const sameFile : {true, false}) {
            auto imported = false;
            for (auto const position : positions) {
                auto const& binding = index.scopes.bindings[position];
                if ((binding.location.file == file) != sameFile
                    || (sameFile && atByte.has_value() && binding.location.start.byte > *atByte))
                    continue;

                auto const target = bindingTarget(index, binding, selector, scope);
                if (!target.has_value() || !reachability.contains(*target, binding.scope, depth + 1))
                    continue;

                // A binding sees only what precedes it; an inline namespace sees all its members.
                auto const targetByte =
                    binding.inlineNamespace ? std::nullopt : std::optional<std::size_t>(binding.location.start.byte);
                auto const match = findNamedThroughBindings(
                    index,
                    reachability,
                    *target,
                    binding.scope,
                    binding.location.file,
                    kind,
                    signature,
                    preferRecordName,
                    depth + 1,
                    targetByte
                );
                if (match.resolution == Resolution::Ambiguous)
                    return match;

                if (match.resolution != Resolution::Found)
                    continue;

                if (resolved != nullptr && resolved != match.candidate)
                    return Match{.resolution = Resolution::Ambiguous};

                resolved = match.candidate;
                imported = true;
            }

            if (imported)
                break;
        }

        return std::nullopt;
    };

    if (auto ambiguous = search(bindingsFor(index.scopes, selector)))
        return *ambiguous;

    // A name declared directly, or imported by declaration, hides names that directives make visible.
    if (resolved == nullptr && direct.resolution == Resolution::Missing && depth < kMaxDirectiveDepth) {
        if (auto ambiguous = search(index.scopes.directives))
            return *ambiguous;
    }

    return resolved == nullptr ? direct : Match{.resolution = Resolution::Found, .candidate = resolved};
}

using detail::TemplateOwnerSelector;

/**
 * @brief Rewrites `Box<T>::put` to name the record that declares `put`, as an out-of-class definition would.
 *
 * Identifiers in the owner's template arguments that name no scanned type stand for template parameters,
 * so `Box<U>::put` finds the primary template and `Box<U*>::put` a partial specialization `Box<T*>`. An
 * owner that matches no scanned record names an instantiation of the primary template.
 */
std::optional<TemplateOwnerSelector>
templateOwnerSelector(
    TargetIndex const& index,
    std::string_view selector,
    std::string_view scope,
    std::optional<Function> const& signature
)
{
    static constexpr std::array kKeywords{
        "const",
        "volatile",
        "signed",
        "unsigned",
        "short",
        "long",
        "int",
        "char",
        "bool",
        "float",
        "double",
        "void",
    };

    auto const separator = type_identity::lastScopeSeparator(selector);
    if (!index.types.has_value() || separator == std::string_view::npos)
        return std::nullopt;

    auto const member = selector.substr(separator + kScopeDelimiter.size());
    auto const owner = selector.substr(0, separator);
    if (!owner.contains('<'))
        return std::nullopt;

    std::vector<TemplateParameter> params;
    static std::regex const kIdentifier(R"([A-Za-z_]\w*)");
    auto const arguments = std::string(owner.substr(owner.find('<')));
    for (auto it = std::sregex_iterator(arguments.begin(), arguments.end(), kIdentifier); it != std::sregex_iterator{};
         ++it) {
        auto const word = it->str();
        auto const position = static_cast<std::size_t>(it->position());
        auto const qualified = std::string_view(arguments).substr(0, position).ends_with(kScopeDelimiter)
            || std::string_view(arguments).substr(position + word.size()).starts_with(kScopeDelimiter);
        if (qualified
            || std::ranges::contains(kKeywords, word)
            || std::ranges::contains(params, word, &TemplateParameter::name)
            || index.types->type(type_identity::TypeSpelling{word}, ScopeName{scope}, {}).starts_with(kScopeDelimiter))
            continue;

        params.push_back({.name = word, .kind = kTypeParameterKind});
    }

    auto rewritten = signature;
    if (rewritten.has_value())
        rewritten->ownerTemplateParams = params;

    auto const absolute = owner.starts_with(kScopeDelimiter);
    for (auto current = absolute ? std::string_view{} : scope;; current = type_identity::enclosingScope(current)) {
        auto const qualified = absolute ? std::string(owner) : std::format("{}{}{}", current, kScopeDelimiter, owner);
        if (auto const found = index.recordsByKey.find(index.types->ownerKey(qualified, params));
            found != index.recordsByKey.end() && !found->second.empty()) {
            return TemplateOwnerSelector{
                .selector = std::format("{}{}{}", found->second, kScopeDelimiter, member),
                .signature = std::move(rewritten),
            };
        }

        if (current.empty() || absolute)
            break;
    }

    std::string stripped;
    auto depth = 0;
    for (auto const character : owner) {
        depth += character == '<' ? 1 : 0;
        if (depth == 0)
            stripped += character;

        depth -= character == '>' && depth > 0 ? 1 : 0;
    }

    return TemplateOwnerSelector{
        .selector = std::format("{}{}{}", stripped, kScopeDelimiter, member),
        .signature = std::move(rewritten),
    };
}

}  // namespace

Match
findNamed(
    TargetIndex const& index,
    SymbolSelector selector,
    ScopeName scope,
    SourceFile const& file,
    std::optional<DocumentationTarget> kind,
    std::optional<Function> const& signature,
    bool preferRecordName,
    std::optional<std::size_t> atByte
)
{
    Reachability reachability(index);
    auto match = findNamedThroughBindings(
        index, reachability, selector, scope, file, kind, signature, preferRecordName, 0, atByte
    );
    if (match.resolution != Resolution::Missing)
        return match;

    auto const rewritten = templateOwnerSelector(index, selector, scope, signature);
    if (!rewritten.has_value())
        return match;

    return findNamedThroughBindings(
        index, reachability, rewritten->selector, scope, file, kind, rewritten->signature, preferRecordName, 0, atByte
    );
}

Match
findSymbol(
    TargetIndex const& index,
    SymbolSelector target,
    ScopeName scope,
    SourceFile const& file,
    bool preferRecordName,
    std::optional<std::size_t> atByte
)
{
    static constexpr auto kOperator = "operator()";
    static constexpr auto kEmptyCallSuffix = "()";

    std::string_view const text = target;
    std::optional<Function> signature;
    if (text.contains('(') && !text.ends_with(kOperator)) {
        signature = vibe::detail::parseFunctionSelector(text);
        if (!signature.has_value())
            return {.resolution = Resolution::Invalid};
    }

    auto const selector = signature ? SymbolSelector{signature->name} : target;
    auto const match = findNamed(index, selector, scope, file, std::nullopt, signature, preferRecordName, atByte);
    if (match.resolution == Resolution::Missing
        && signature.has_value()
        && signature->parameters.empty()
        && !signature->qualifiers.isVariadic
        && text.ends_with(kEmptyCallSuffix)) {
        return findNamed(
            index, selector, scope, file, DocumentationTarget::Function, std::nullopt, preferRecordName, atByte
        );
    }

    return match;
}

Match
findUniqueUnqualifiedSymbol(TargetIndex const& index, std::string_view name)
{
    Match match{.resolution = Resolution::Missing};
    for (auto const& [kind, names] : index.names) {
        if (kind == DocumentationTarget::Macro)
            continue;

        for (auto const& [qualifiedName, candidates] : names) {
            if (qualifiedName.size() < name.size() + kScopeDelimiter.size()
                || !qualifiedName.ends_with(name)
                || qualifiedName.substr(
                       qualifiedName.size() - name.size() - kScopeDelimiter.size(), kScopeDelimiter.size()
                   ) != kScopeDelimiter)
                continue;

            for (auto const& candidate : candidates) {
                if (match.candidate != nullptr)
                    return {.resolution = Resolution::Ambiguous};

                match = {.resolution = Resolution::Found, .candidate = &candidate};
                if (kind == DocumentationTarget::Record
                    || kind == DocumentationTarget::Concept
                    || kind == DocumentationTarget::Enumeration
                    || kind == DocumentationTarget::Namespace)
                    break;
            }
        }
    }

    return match;
}

TargetIndex
buildTargetIndex(Context& context, bool allSymbols, std::unordered_set<DocumentationTarget> const& requested)
{
    TargetIndex index;
    index.types.emplace(context);
    auto const addRecordKeys = [&](auto const& records) {
        for (auto const& record : records) {
            if (record.name.empty())
                continue;

            auto const [entry, inserted] =
                index.recordsByKey.try_emplace(index.types->recordKey(record.name), record.name);
            if (!inserted && entry->second != record.name)
                entry->second.clear();
        }
    };
    addRecordKeys(context.classes);
    addRecordKeys(context.structs);
    addRecordKeys(context.unions);
    index.scopes.bindings = context.scopeBindings;
    std::unordered_set<std::string> seenDirectives;
    for (auto const [position, binding] : std::views::enumerate(index.scopes.bindings)) {
        if (binding.namespaceDirective) {
            index.scopes.directives.push_back(position);
            if (seenDirectives.insert(std::format("{}{}{}", binding.scope, '\0', binding.target)).second)
                index.scopes.distinctDirectives.push_back(position);
        } else if (binding.inlineNamespace) {
            index.scopes.inlineNamespaces.push_back(position);
        } else {
            index.scopes.byName[binding.name].push_back(position);
        }
    }

    auto const indexNamed = [&](DocumentationTarget kind, auto& entities) {
        if (!allSymbols && !requested.contains(DocumentationTarget::Function) && !requested.contains(kind))
            return;

        auto& names = index.names[kind];
        for (auto& entity : entities) {
            if (!entity.name.empty()) {
                names[entity.name].push_back({
                    .locations = &entity.locations,
                    .doc = &entity.doc,
                    .primary = primaryLocation(entity.locations),
                });
            }
        }
    };
    indexNamed(DocumentationTarget::Concept, context.concepts);
    indexNamed(DocumentationTarget::Record, context.classes);
    indexNamed(DocumentationTarget::Record, context.structs);
    indexNamed(DocumentationTarget::Record, context.unions);
    indexNamed(DocumentationTarget::Variable, context.variables);
    indexNamed(DocumentationTarget::Enumeration, context.enums);
    indexNamed(DocumentationTarget::Macro, context.macros);
    if (allSymbols || requested.contains(DocumentationTarget::Function)) {
        indexNamed(DocumentationTarget::Namespace, context.namespaces);
        indexNamed(DocumentationTarget::Alias, context.typeAliases);
        auto& names = index.names[DocumentationTarget::Enumerator];
        for (auto& definition : context.enums) {
            if (definition.name.empty())
                continue;

            for (auto& entry : definition.enumerators) {
                auto const candidate = Candidate{
                    .locations = &entry.locations,
                    .doc = &entry.doc,
                    .primary = primaryLocation(entry.locations),
                };
                names[std::format("{}{}{}", definition.name, kScopeDelimiter, entry.name)].push_back(candidate);
                if (!definition.isScoped) {
                    auto const end = definition.name.rfind(kScopeDelimiter);
                    names[std::format("{}{}{}", definition.name.substr(0, end), kScopeDelimiter, entry.name)]
                        .push_back(candidate);
                }
            }
        }

        auto& functions = index.names[DocumentationTarget::Function];
        auto const addFunction = [&](std::string name, auto& function) {
            functions[std::move(name)].push_back({
                .identityKey = function.identityKey.empty()
                    ? callable_identity::canonicalKey(function, *index.types)
                    : function.identityKey,
                .locations = &function.locations,
                .doc = &function.doc,
                .parameters = &function.parameters,
                .templateParameters = &function.templateParams,
                .qualifiers = &function.qualifiers,
                .isConst = function.isConst,
                .primary = primaryLocation(function.locations),
            });
        };
        for (auto& function : context.functions)
            addFunction(function.name, function);

        for (auto& member : context.memberFunctions)
            addFunction(std::format("{}{}{}", member.className, kScopeDelimiter, member.name), member);
    }

    for (auto const& names : index.names | std::views::values) {
        for (auto const& name : names | std::views::keys)
            index.lastComponents.emplace(lastSpelledComponent(name));
    }

    return index;
}

Match
findReferenceSymbol(
    TargetIndex const& index,
    SymbolSelector target,
    ScopeName scope,
    SourceFile const& file,
    std::optional<std::size_t> atByte
)
{
    auto match = findSymbol(index, target, scope, file, true, atByte);
    if (match.resolution == Resolution::Missing
        && !target.value_of().contains(kScopeDelimiter)
        && isQualifiedName(target))
        match = findUniqueUnqualifiedSymbol(index, target);

    return match;
}

}  // namespace vibe::symbol_resolution
