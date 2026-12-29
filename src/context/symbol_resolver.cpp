#include "context/symbol_resolver.hpp"

#include "context/callable_identity.hpp"
#include "context/detail/binding_lookup.hpp"
#include "context/detail/reachability.hpp"
#include "context/detail/scope_bindings.hpp"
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
#include <functional>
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

namespace {

/**
 * @brief The hashes of a name without its leading `::`, and of what remains of it after dropping leading components.
 *
 * @param name A name, qualified or not
 * @return A view of the hashes of `a::b::c`, `b::c`, and `c` for `::a::b::c`; it refers to the text of @p name
 */
auto
suffixHashes(std::string_view name)
{
    name = detail::withoutLeadingDelimiter(name);

    return std::views::iota(0uz, name.size() + 1)
        | std::views::filter([name](std::size_t start) {
               return start == 0 || name.substr(0, start).ends_with(kScopeDelimiter);
           })
        | std::views::transform([name](std::size_t start) {
               return std::hash<std::string_view>{}(name.substr(start));
           });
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
    detail::Reachability reachability(index);
    std::filesystem::path const& path = file;
    auto const fileId = index.scopes.files.find(path);
    detail::BindingLookup::Origin const origin{
        .file = &path,
        .fileId = fileId == index.scopes.files.end() ? std::nullopt : std::optional(fileId->second),
        .atByte = atByte,
    };
    auto const match =
        detail::BindingLookup(index, reachability, kind, signature, preferRecordName).find(selector, scope, origin);
    if (match.resolution != Resolution::Missing)
        return match;

    auto const rewritten = templateOwnerSelector(index, selector, scope, signature);
    if (!rewritten.has_value())
        return match;

    return detail::BindingLookup(index, reachability, kind, rewritten->signature, preferRecordName)
        .find(rewritten->selector, scope, origin);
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
    auto const qualifiedNames = index.lastComponents.find(name);
    if (qualifiedNames == index.lastComponents.end())
        return match;

    for (auto const& [kind, names] : index.names) {
        if (kind == DocumentationTarget::Macro)
            continue;

        auto const isQualified = [&](std::string const& candidate) { return candidate != name; };
        for (auto const& qualifiedName : qualifiedNames->second | std::views::filter(isQualified)) {
            auto const found = names.find(qualifiedName);
            if (found == names.end())
                continue;

            for (auto const& candidate : found->second) {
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
    std::unordered_map<std::string, std::size_t> seenDirectives;
    for (auto const [position, binding] : std::views::enumerate(index.scopes.bindings)) {
        index.scopes.fileIds
            .push_back(index.scopes.files.try_emplace(binding.location.file, index.scopes.files.size()).first->second);
        if (binding.namespaceDirective) {
            auto const [group, inserted] = seenDirectives.try_emplace(
                std::format("{}{}{}", binding.scope, '\0', binding.target), index.scopes.distinctDirectives.size()
            );
            if (inserted) {
                index.scopes.distinctDirectives.push_back(position);
                index.scopes.directiveGroups.emplace_back();
            }

            index.scopes.directiveGroups[group->second].push_back(position);
        } else if (binding.inlineNamespace) {
            index.scopes.inlineNamespaces.push_back(position);
        } else {
            index.scopes.byName[binding.name].push_back(position);
        }
    }

    for (auto& repetitions : index.scopes.directiveGroups) {
        std::ranges::stable_sort(repetitions, {}, [&](std::size_t position) { return index.scopes.fileIds[position]; });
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

    for (auto const& name : index.names | std::views::values | std::views::join | std::views::keys) {
        index.lastComponents[std::string(detail::lastSpelledComponent(name))].insert(name);
        index.nameSuffixes.insert_range(suffixHashes(name));
    }

    auto const addRewrite = [&](std::string_view replaced, BindingRewrite const& rewrite) {
        for (auto const hash : suffixHashes(replaced)) {
            if (auto& rewrites = index.rewrites[hash]; !std::ranges::contains(rewrites, rewrite))
                rewrites.push_back(rewrite);
        }
    };
    auto const toBinding =
        std::views::transform([&](std::size_t position) -> auto const& { return index.scopes.bindings[position]; });
    for (auto const& binding : index.scopes.distinctDirectives | toBinding)
        addRewrite(binding.scope, {.target = binding.target, .isDirective = true});

    for (auto const& binding : index.scopes.inlineNamespaces | toBinding)
        addRewrite(binding.scope, {.target = binding.target});

    for (auto const& binding : index.scopes.byName | std::views::values | std::views::join | toBinding) {
        addRewrite(
            std::format("{}{}{}", binding.scope, kScopeDelimiter, binding.name),
            {.target = binding.target, .introducesName = true}
        );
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
