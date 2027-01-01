#include "context/context_merger.hpp"

#include "context/callable_identity.hpp"
#include "context/detail/context_merger_types.hpp"
#include "context/detail/record_owners.hpp"
#include "context/documentation_resolver.hpp"
#include "context/include_resolver.hpp"
#include "context/specializations.hpp"
#include "context/type_identity.hpp"
#include "core/constants.hpp"
#include "core/execution.hpp"
#include "core/profile.hpp"
#include "core/types.hpp"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <format>
#include <map>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace vibe {
namespace {

/**
 * @brief The template kind of a merged entity: an explicit instantiation definition outranks an `extern template`
 * declaration of the same instantiation, whichever is scanned first.
 */
std::string
mergedTemplateKind(std::string const& existing, std::string const& incoming)
{
    static constexpr auto kDefinition = "explicit-instantiation";
    static constexpr auto kDeclaration = "explicit-instantiation-declaration";

    if (existing.empty() || (existing == kDeclaration && incoming == kDefinition))
        return incoming;

    return existing;
}

constexpr auto kMergedContextsLog =
    "Combined contexts: {} namespaces, {} classes, {} structs, {} functions, {} member functions";
constexpr auto kMergeContextsError = "Error merging contexts: {}";
constexpr auto kUnknownMergeError = "Unknown error merging contexts";

/**
 * @brief Whether a path names an implementation file rather than a header.
 *
 * @param file The path
 * @return Whether its extension is that of a C or C++ source file
 */
bool
isImplementationFile(std::filesystem::path const& file)
{
    static constexpr auto kExtensions = std::array<std::string_view, 5>{".c", ".cc", ".cpp", ".cxx", ".c++"};
    return std::ranges::contains(kExtensions, file.extension().string());
}

/**
 * @brief Keeps one comment when several document the same entity, and records where the others are.
 *
 * A comment in a header wins over one in an implementation file, then the earliest location, so the choice does not
 * depend on scan order. Documentation shared from a member group never displaces a comment of the entity's own.
 *
 * @param existing The documentation kept so far
 * @param incoming Documentation from another declaration of the same entity
 */
void
mergeDocumentation(std::optional<Document>& existing, std::optional<Document> const& incoming)
{
    if (not incoming.has_value() || incoming->inheritedFromMemberGroup)
        return;

    if (not existing.has_value() || existing->inheritedFromMemberGroup) {
        existing = incoming;
        return;
    }

    auto& document = *existing;
    if (not document.location.has_value() || not incoming->location.has_value())
        return;

    auto const kept = *document.location;
    auto const& other = *incoming->location;
    auto const rank = [](SourceRange const& location) {
        return std::tuple(isImplementationFile(location.file), location.file, location.start.byte);
    };
    if (rank(kept) == rank(other))
        return;

    auto duplicates = std::move(document.duplicateLocations);
    duplicates.append_range(incoming->duplicateLocations);
    if (rank(other) < rank(kept)) {
        duplicates.push_back(kept);
        document = *incoming;
    } else {
        duplicates.push_back(other);
    }

    std::ranges::sort(duplicates, {}, rank);
    auto const repeated = std::ranges::unique(duplicates, {}, rank);
    duplicates.erase(repeated.begin(), repeated.end());
    document.duplicateLocations = std::move(duplicates);
}

/**
 * @brief The start of a document's comment, to tell which of several comments was kept.
 *
 * @param doc The documentation, if any
 * @return The file and byte where the comment starts, if known
 */
std::optional<std::pair<std::filesystem::path, std::size_t>>
commentStart(std::optional<Document> const& doc)
{
    if (not doc.has_value() || not doc->location.has_value())
        return std::nullopt;

    return std::pair(doc->location->file, doc->location->start.byte);
}

void
mergeNamespaces(Context const& source, Context& target, std::unordered_map<std::string, std::size_t>& namespaceMap)
{
    for (auto const& ns : source.namespaces) {
        auto const it = namespaceMap.find(ns.name);
        if (it == namespaceMap.end()) {
            namespaceMap[ns.name] = target.namespaces.size();
            target.namespaces.push_back(ns);
        } else {
            mergeDocumentation(target.namespaces[it->second].doc, ns.doc);

            auto& locations = target.namespaces[it->second].locations;
            locations.append_range(ns.locations);
        }
    }
}

template <typename Entity>
void
mergeNamedEntities(
    std::vector<Entity> const& source,
    std::vector<Entity>& target,
    std::unordered_map<std::string, std::size_t>& index
)
{
    static constexpr auto kAtSign = "@";

    for (auto const& entity : source) {
        auto key = entity.name;
        if constexpr (std::same_as<Entity, Enum> || std::same_as<Entity, Union>) {
            if (key.empty()) {
                if (entity.locations.empty() || entity.locations.front().file.empty()) {
                    target.push_back(entity);
                    continue;
                }

                auto const& location = entity.locations.front();
                key = std::format("{}:{}", location.file.string(), location.start.byte);
            }
        }

        if constexpr (std::same_as<Entity, Variable>) {
            if (entity.isStatic && entity.className.empty() && !entity.locations.empty())
                key += kAtSign + entity.locations.front().file.string();
        }

        if constexpr (std::same_as<Entity, Macro>) {
            key += entity.isFunctionLike ? '(' : ' ';
            for (auto const& parameter : entity.parameters)
                key += parameter + ',';

            key += ')' + entity.replacement;
            if (!entity.locations.empty())
                key += '@' + entity.locations.front().file.string();
        }

        if constexpr (std::same_as<Entity, ModuleUnit>) {
            key += ':' + entity.partition;
            if (!entity.locations.empty())
                key += '@' + entity.locations.front().file.string();
        }

        auto const [entry, inserted] = index.try_emplace(std::move(key), target.size());
        if (inserted) {
            target.push_back(entity);
            continue;
        }

        auto& existing = target[entry->second];
        mergeDocumentation(existing.doc, entity.doc);

        if constexpr (requires { existing.templateParams; }) {
            if (existing.templateParams.empty())
                existing.templateParams = entity.templateParams;
        }

        if constexpr (requires { existing.record; }) {
            if (existing.record.enclosingRecord.empty())
                existing.record.enclosingRecord = entity.record.enclosingRecord;

            if (existing.record.access.empty())
                existing.record.access = entity.record.access;

            existing.record.templateKind = mergedTemplateKind(existing.record.templateKind, entity.record.templateKind);

            if (existing.record.bases.empty())
                existing.record.bases = entity.record.bases;

            for (auto const& relationship : entity.record.friends) {
                if (std::ranges::find(
                        existing.record.friends, relationship.declaration, &FriendDeclaration::declaration
                    )
                    == existing.record.friends.end())
                    existing.record.friends.push_back(relationship);
            }
        }

        if constexpr (std::same_as<Entity, Enum>) {
            if (existing.access.empty())
                existing.access = entity.access;

            if (existing.underlyingType.empty())
                existing.underlyingType = entity.underlyingType;

            std::unordered_map<std::string, std::size_t> enumerators;
            for (auto const [index, enumerator] : std::views::enumerate(existing.enumerators))
                enumerators.emplace(enumerator.name, index);

            mergeNamedEntities(entity.enumerators, existing.enumerators, enumerators);
        }

        if constexpr (std::same_as<Entity, TypeAlias>) {
            if (existing.access.empty())
                existing.access = entity.access;
        }

        if constexpr (std::same_as<Entity, Variable>) {
            if (existing.initializer.empty())
                existing.initializer = entity.initializer;

            if (existing.className.empty())
                existing.className = entity.className;

            if (existing.access.empty())
                existing.access = entity.access;

            existing.isStatic |= entity.isStatic;
            existing.isConstexpr |= entity.isConstexpr;
        }

        existing.locations.append_range(entity.locations);
    }
}

using RecordNames = detail::RecordNames;
using detail::RecordOwners;

using detail::NamespaceAliases;

std::optional<std::string>
aliasTarget(Context::ScopeBinding const& binding, NamespaceAliases const& aliases)
{
    auto const delimiter = constants::kNamespaceDelimiter;
    auto const known = [&](std::string const& name) {
        return aliases.namespaces.contains(name) || aliases.byName.contains(name);
    };
    if (binding.target.starts_with(delimiter))
        return known(binding.target) ? std::optional(binding.target) : std::nullopt;

    // As in C++ lookup, the innermost enclosing scope that declares the target wins.
    std::string_view scope = binding.scope;
    for (;;) {
        auto candidate = std::format("{}{}{}", scope, delimiter, binding.target);
        if (known(candidate))
            return candidate;

        if (scope.empty())
            return std::nullopt;

        auto const parent = scope.rfind(delimiter);
        scope = parent == std::string_view::npos ? std::string_view{} : scope.substr(0, parent);
    }
}

std::optional<std::string>
uniqueAliasTarget(
    std::vector<Context::ScopeBinding const*> const& bindings,
    NamespaceAliases const& aliases,
    std::filesystem::path const& file
)
{
    // An alias declared in the definition's own file wins; otherwise every declaration must agree.
    for (auto const sameFile : {true, false}) {
        std::optional<std::string> target;
        for (auto const* binding : bindings) {
            if (sameFile && binding->location.file != file)
                continue;

            auto resolved = aliasTarget(*binding, aliases);
            if (!resolved.has_value())
                continue;

            if (target.has_value() && *target != *resolved)
                return std::nullopt;

            target = std::move(resolved);
        }

        if (target.has_value())
            return target;
    }

    return std::nullopt;
}

std::string
canonicalNamespaceName(std::string name, NamespaceAliases const& aliases, std::filesystem::path const& file)
{
    static constexpr auto kMaxAliasDepth = 16;
    auto const delimiter = constants::kNamespaceDelimiter;
    auto original = name;
    for (auto depth = 0; depth < kMaxAliasDepth; ++depth) {
        std::vector<Context::ScopeBinding const*> const* bindings = nullptr;
        auto prefixSize = 0uz;
        for (auto end = name.find(delimiter, delimiter.size()); end != std::string::npos;
             end = name.find(delimiter, end + delimiter.size())) {
            if (auto const found = aliases.byName.find(name.substr(0, end)); found != aliases.byName.end()) {
                bindings = &found->second;
                prefixSize = end;
                break;
            }
        }

        if (bindings == nullptr)
            return name;

        auto const target = uniqueAliasTarget(*bindings, aliases, file);
        if (!target.has_value())
            return original;

        name = *target + name.substr(prefixSize);
    }

    return original;
}

template <typename Callable>
std::filesystem::path
callableFile(Callable const& callable)
{
    return callable.locations.empty() ? std::filesystem::path{} : callable.locations.front().file;
}

Function
canonicalFunction(Function function, NamespaceAliases const& aliases)
{
    if (aliases.byName.empty())
        return function;

    auto const file = callableFile(function);
    auto name = canonicalNamespaceName(function.name, aliases, file);
    if (name != function.name) {
        if (function.writtenNames.empty())
            function.writtenNames.assign(function.locations.size(), function.name);

        function.name = std::move(name);
    }

    function.qualifiedOwner = canonicalNamespaceName(std::move(function.qualifiedOwner), aliases, file);

    return function;
}

MemberFunction
canonicalMember(MemberFunction member, NamespaceAliases const& aliases)
{
    if (aliases.byName.empty())
        return member;

    auto owner = canonicalNamespaceName(member.className, aliases, callableFile(member));
    if (owner != member.className) {
        if (member.writtenNames.empty()) {
            member.writtenNames.assign(
                member.locations.size(),
                std::format("{}{}{}", member.className, constants::kNamespaceDelimiter, member.name)
            );
        }

        member.className = std::move(owner);
    }

    return member;
}

void
indexRecords(Context const& context, RecordNames& records)
{
    records.insert_range(context.classes | std::views::transform(&Class::name));
    records.insert_range(context.structs | std::views::transform(&Struct::name));
    records.insert_range(
        context.unions | std::views::transform(&Union::name) | std::views::filter([](std::string const& name) {
            return !name.empty();
        })
    );
}

/**
 * @brief Splits a qualified name into its owner and last component, ignoring `::` inside template arguments.
 */
std::pair<std::string_view, std::string_view>
splitOwner(std::string_view name)
{
    auto const separator = type_identity::lastScopeSeparator(name);
    if (separator == std::string_view::npos)
        return {std::string_view{}, name};

    return {name.substr(0, separator), name.substr(separator + constants::kNamespaceDelimiter.size())};
}

/**
 * @brief Names static member definitions of class templates after their record, so they merge with the declaration.
 *
 * `template <class U> int Box<U>::count = 0;` becomes `::api::Box::count`; its header is the class's, not its own.
 */
std::optional<std::vector<Variable>>
withRecordOwners(std::vector<Variable> const& variables, RecordOwners const& owners)
{
    auto const isTemplateMember = [](Variable const& variable) {
        return variable.className.empty() && splitOwner(variable.name).first.contains('<');
    };
    if (std::ranges::none_of(variables, isTemplateMember))
        return std::nullopt;

    auto result = variables;
    for (auto& variable : result) {
        if (!isTemplateMember(variable))
            continue;

        auto const [owner, member] = splitOwner(variable.name);
        if (auto record = owners.recordOf(owner, variable.templateParams)) {
            variable.name = std::format("{}{}{}", *record, constants::kNamespaceDelimiter, member);
            variable.templateParams.clear();
        }
    }

    return result;
}

MemberFunction
asMemberFunction(Function function, std::string className)
{
    auto const shortName = type_identity::baseName(className);
    auto name = function.name.substr(function.qualifiedOwner.size() + constants::kNamespaceDelimiter.size());
    auto const isConstructor = name == shortName;
    auto const isDestructor = name == std::format("~{}", shortName);

    return {
        .locations = std::move(function.locations),
        .name = std::move(name),
        .className = std::move(className),
        .returnType = std::move(function.returnType),
        .parameters = std::move(function.parameters),
        .calls = std::move(function.calls),
        .templateParams = std::move(function.templateParams),
        .ownerTemplateParams = std::move(function.ownerTemplateParams),
        .isConstructor = isConstructor,
        .isDestructor = isDestructor,
        .isConst = function.isConst,
        .doc = std::move(function.doc),
        .qualifiers = std::move(function.qualifiers),
        .memberGroupLocation = std::move(function.memberGroupLocation),
        .writtenNames = std::move(function.writtenNames),
        .identityKey = std::move(function.identityKey),
        .specializationOf = std::move(function.specializationOf),
    };
}

using detail::CallableEntry;
using detail::CallableIndex;
using detail::KeyedCallables;

/**
 * @brief Whether occurrence @p lhs should provide the displayed spelling instead of @p rhs.
 *
 * A documented occurrence wins, then one declared inside its class, then the earliest location, so the result does
 * not depend on scan order.
 */
bool
isPreferredSpelling(CallableEntry const& lhs, CallableEntry const& rhs)
{
    if (lhs.documented != rhs.documented)
        return lhs.documented;

    if (lhs.inClass != rhs.inClass)
        return lhs.inClass;

    return std::tie(lhs.file, lhs.byte) < std::tie(rhs.file, rhs.byte);
}

/**
 * @brief Whether a member is declared inside its record's body rather than defined out of class.
 *
 * An out-of-class definition in the record's own file is already a member when it reaches the merge.
 */
bool
isDeclaredInClass(MemberFunction const& member, std::unordered_map<std::string, SourceRange> const& namedTypes)
{
    auto const record = namedTypes.find(member.className);
    if (record == namedTypes.end())
        return false;

    auto const& body = record->second;

    return std::ranges::any_of(member.locations, [&](SourceRange const& location) {
        return location.file == body.file
            && location.start.byte >= body.start.byte
            && location.start.byte < body.end.byte;
    });
}

template <typename Callable>
CallableEntry
spellingOf(Callable const& callable, std::size_t position, bool inClass)
{
    auto entry = CallableEntry{
        .position = position,
        .documented = callable.doc.has_value() && !callable.doc->inheritedFromMemberGroup,
        .inClass = inClass,
    };
    auto const earliest =
        std::ranges::min_element(callable.locations, [](SourceRange const& lhs, SourceRange const& rhs) {
            return std::tie(lhs.file, lhs.start.byte) < std::tie(rhs.file, rhs.start.byte);
        });
    if (earliest != callable.locations.end()) {
        entry.file = earliest->file;
        entry.byte = earliest->start.byte;
    }

    return entry;
}

template <typename Callable>
void
mergeCallable(Callable source, std::vector<Callable>& target, CallableIndex& index, std::string key, bool inClass)
{
    if (source.writtenNames.empty()) {
        if constexpr (std::same_as<Callable, MemberFunction>) {
            source.writtenNames.assign(
                source.locations.size(),
                std::format("{}{}{}", source.className, constants::kNamespaceDelimiter, source.name)
            );
        } else {
            source.writtenNames.assign(source.locations.size(), source.name);
        }
    }

    source.identityKey = key;
    auto const [entry, inserted] = index.try_emplace(std::move(key), spellingOf(source, target.size(), inClass));
    if (inserted) {
        if (source.doc.has_value() && source.doc->inheritedFromMemberGroup)
            source.doc.reset();

        target.push_back(std::move(source));
        return;
    }

    auto& existing = target[entry->second.position];

    // Equivalent declarations may spell types differently; show one occurrence's spelling consistently.
    if (auto const spelling = spellingOf(source, entry->second.position, inClass);
        isPreferredSpelling(spelling, entry->second)) {
        for (auto&& [into, from] : std::views::zip(existing.parameters, source.parameters))
            into.type = from.type;

        if (!source.returnType.empty())
            existing.returnType = source.returnType;

        if (!source.templateParams.empty())
            existing.templateParams = source.templateParams;

        existing.ownerTemplateParams = source.ownerTemplateParams;

        existing.qualifiers.requiresClauses = source.qualifiers.requiresClauses;
        entry->second = spelling;
    }

    auto const before = commentStart(existing.doc);
    mergeDocumentation(existing.doc, source.doc);
    auto const takeDocumentation = existing.doc.has_value() && commentStart(existing.doc) != before;

    for (auto&& [into, from] : std::views::zip(existing.parameters, source.parameters)) {
        if (!from.name.empty() && (into.name.empty() || takeDocumentation))
            into.name = from.name;

        // A default argument is written in one declaration only, usually the header's, not the definition's.
        if (into.defaultValue.empty())
            into.defaultValue = from.defaultValue;
    }

    if (existing.templateParams.empty())
        existing.templateParams = source.templateParams;

    if (existing.returnType.empty())
        existing.returnType = source.returnType;

    for (auto const& call : source.calls) {
        if (not std::ranges::contains(existing.calls, call))
            existing.calls.push_back(call);
    }

    existing.qualifiers.templateKind =
        mergedTemplateKind(existing.qualifiers.templateKind, source.qualifiers.templateKind);
    if (existing.qualifiers.exceptionSpecification.empty())
        existing.qualifiers.exceptionSpecification = source.qualifiers.exceptionSpecification;

    if (existing.qualifiers.explicitSpecifier.empty())
        existing.qualifiers.explicitSpecifier = source.qualifiers.explicitSpecifier;

    existing.qualifiers.isDefaulted |= source.qualifiers.isDefaulted;
    existing.qualifiers.isDeleted |= source.qualifiers.isDeleted;
    existing.qualifiers.isConstexpr |= source.qualifiers.isConstexpr;
    existing.qualifiers.isConsteval |= source.qualifiers.isConsteval;
    existing.qualifiers.isCoroutine |= source.qualifiers.isCoroutine;
    if (not existing.memberGroupLocation.has_value())
        existing.memberGroupLocation = source.memberGroupLocation;

    for (auto const& attribute : source.qualifiers.attributes) {
        if (!std::ranges::contains(existing.qualifiers.attributes, attribute))
            existing.qualifiers.attributes.push_back(attribute);
    }

    if constexpr (std::same_as<Callable, Function>) {
        if (existing.declaringRecord.empty())
            existing.declaringRecord = source.declaringRecord;
    }

    if constexpr (std::same_as<Callable, MemberFunction>) {
        if (existing.access.empty())
            existing.access = source.access;

        existing.isStatic |= source.isStatic;
        existing.isVirtual |= source.isVirtual;
        existing.isOverride |= source.isOverride;
        existing.isPureVirtual |= source.isPureVirtual;
        existing.isConstructor |= source.isConstructor;
        existing.isDestructor |= source.isDestructor;
    }

    existing.locations.append_range(source.locations);
    existing.writtenNames.append_range(source.writtenNames);
}

/**
 * @brief Computes the keys of all callables of one source file.
 *
 * @param source The context of the file
 * @param aliases The namespace aliases of all files
 * @param owners The records of all files, which tell member functions from free ones
 * @param types The types of all files
 * @return The callables with canonical names and their keys
 */
KeyedCallables
keyedCallables(
    Context const& source,
    NamespaceAliases const& aliases,
    RecordOwners const& owners,
    type_identity::TypeNormalizer const& types
)
{
    KeyedCallables result;
    result.functions.reserve(source.functions.size());
    for (auto const& function : source.functions) {
        auto canonical = canonicalFunction(function, aliases);
        if (auto owner = owners.recordOf(canonical)) {
            auto member = asMemberFunction(std::move(canonical), std::move(*owner));
            auto key = callable_identity::canonicalKey(member, types);
            result.members.push_back({.member = std::move(member), .key = std::move(key)});
        } else {
            auto key = callable_identity::canonicalKey(canonical, types);
            result.functions.emplace_back(std::move(canonical), std::move(key));
        }
    }

    result.members.append_range(
        source.memberFunctions | std::views::transform([&](MemberFunction const& original) {
            auto member = canonicalMember(original, aliases);
            auto key = callable_identity::canonicalKey(member, types);
            auto const inClass = isDeclaredInClass(member, source.namedTypes);

            return KeyedCallables::Member{.member = std::move(member), .key = std::move(key), .inClass = inClass};
        })
    );

    return result;
}

void
mergeComments(Context const& source, Context& target)
{
    target.comments.append_range(source.comments);
}

}  // namespace

void
ContextMerger::resolveMemberFunctions(Context& context)
{
    RecordNames records;
    indexRecords(context, records);
    auto const types = type_identity::TypeNormalizer(context);
    auto const owners = RecordOwners(records, types);
    std::vector<Function> functions;
    functions.reserve(context.functions.size());
    for (auto& function : context.functions) {
        if (auto owner = owners.recordOf(function)) {
            context.memberFunctions.push_back(asMemberFunction(std::move(function), std::move(*owner)));
        } else {
            functions.push_back(std::move(function));
        }
    }

    context.functions = std::move(functions);
}

void
ContextMerger::resolveRecordRelationships(Context& context)
{
    static constexpr auto kClass = "class ";
    static constexpr auto kStruct = "struct ";
    static constexpr auto kUnion = "union ";

    constexpr auto kDelimiter = constants::kNamespaceDelimiter;
    std::unordered_map<std::string_view, RecordDetails*> records;
    auto const index = [&](auto& entities) {
        for (auto& entity : entities) {
            if (entity.name.empty())
                continue;

            auto const [entry, inserted] = records.try_emplace(entity.name, &entity.record);
            if (!inserted && entry->second->bases.empty() && !entity.record.bases.empty())
                entry->second = &entity.record;
        }
    };
    index(context.classes);
    index(context.structs);
    index(context.unions);

    std::unordered_map<std::string_view, TypeAlias const*> aliases;
    for (auto const& alias : context.typeAliases) {
        if (alias.templateParams.empty())
            aliases.try_emplace(alias.name, &alias);
    }

    auto const resolveBase = [&](std::string_view type, std::string_view scope) {
        std::unordered_set<std::string_view> visited;
        while (!type.empty()) {
            for (std::string_view const prefix : {kClass, kStruct, kUnion}) {
                if (type.starts_with(prefix)) {
                    type.remove_prefix(prefix.size());
                    break;
                }
            }

            auto const absolute = type.starts_with(kDelimiter);
            auto const candidate = absolute ? std::string(type) : std::format("{}{}{}", scope, kDelimiter, type);
            if (auto const found = records.find(candidate); found != records.end())
                return found->first;

            if (auto const alias = aliases.find(candidate); alias != aliases.end()) {
                if (!visited.insert(alias->first).second)
                    break;

                type = alias->second->targetType;
                scope = alias->first.substr(0, alias->first.rfind(kDelimiter));
                continue;
            }

            auto const parent = scope.rfind(kDelimiter);
            if (absolute || parent == std::string_view::npos)
                break;

            scope = scope.substr(0, parent);
        }

        return std::string_view{};
    };

    for (auto const& [name, record] : records)
        record->derivedRecords.clear();

    for (auto const& [name, record] : records) {
        auto const scope = name.substr(0, name.rfind(kDelimiter));
        for (auto& base : record->bases) {
            auto const resolved = resolveBase(base.type, scope);
            base.qualifiedName = resolved == name ? std::string_view{} : resolved;
            if (base.qualifiedName.empty())
                continue;

            auto& derived = records.at(resolved)->derivedRecords;
            if (!std::ranges::contains(derived, name))
                derived.emplace_back(name);
        }
    }

    for (auto const& [name, record] : records)
        std::ranges::sort(record->derivedRecords);

    std::unordered_map<std::string_view, std::vector<MemberFunction const*>> members;
    for (auto const& member : context.memberFunctions)
        members[member.className].push_back(&member);

    using Signatures = std::unordered_set<std::string>;
    std::unordered_map<std::string_view, Signatures> pureVirtual;
    auto const types = type_identity::TypeNormalizer(context);
    auto const unresolvedPure = [&](auto&& self, std::string_view name) -> Signatures const& {
        auto const [entry, inserted] = pureVirtual.try_emplace(name);
        auto& unresolved = entry->second;
        if (!inserted)
            return unresolved;

        for (auto const& base : records.at(name)->bases) {
            if (base.qualifiedName.empty())
                continue;

            auto const& inherited = self(self, base.qualifiedName);
            unresolved.insert(inherited.begin(), inherited.end());
        }

        if (auto const found = members.find(name); found != members.end()) {
            std::unordered_map<std::string, bool> declared;

            // With nothing inherited to override, only the class's own pure functions matter.
            auto const inheritsPure = !unresolved.empty();
            for (auto const* member : found->second) {
                if (!member->isConstructor && !member->isStatic && (inheritsPure || member->isPureVirtual)) {
                    declared[callable_identity::canonicalKey(*member, types, false)] |= member->isPureVirtual;
                }
            }

            for (auto const& [signature, isPure] : declared) {
                if (isPure) {
                    unresolved.insert(signature);
                } else {
                    unresolved.erase(signature);
                }
            }
        }

        return unresolved;
    };
    for (auto const& [name, record] : records)
        record->isAbstract = !unresolvedPure(unresolvedPure, name).empty();
}

std::expected<Context, std::string>
ContextMerger::merge(std::vector<Context> contexts, DistributeGroupDocs distributeGroupDocs, ResolveDocs resolveDocs)
{
    // Merging in path order makes every first-come choice independent of scan order; sources without a path keep
    // their relative order.
    std::ranges::stable_sort(contexts, {}, &Context::sourcePath);

    return mergeSorted(contexts, distributeGroupDocs, resolveDocs);
}

std::expected<Context, std::string>
ContextMerger::mergeSorted(
    std::span<Context const> contexts,
    DistributeGroupDocs distributeGroupDocs,
    ResolveDocs resolveDocs
)
try {
    RecordNames records;
    NamespaceAliases aliases;
    for (auto const& context : contexts)
        indexRecords(context, records);

    for (auto const& source : contexts) {
        aliases.namespaces.insert_range(source.namespaces | std::views::transform(&Namespace::name));

        for (auto const& binding : source.scopeBindings) {
            if (binding.namespaceAlias) {
                aliases.byName[std::format("{}{}{}", binding.scope, constants::kNamespaceDelimiter, binding.name)]
                    .push_back(&binding);
            }
        }
    }

    auto const types = type_identity::TypeNormalizer(contexts);
    auto const owners = RecordOwners(records, types);
    detail::MergeState combined;
    std::size_t functionCount = 0;
    std::size_t memberCount = 0;
    std::size_t commentCount = 0;
    std::size_t pageCount = 0;
    for (auto const& source : contexts) {
        functionCount += source.functions.size();
        memberCount += source.memberFunctions.size();
        commentCount += source.comments.size();
        pageCount += source.pages.size();
    }

    combined.context.functions.reserve(functionCount);
    combined.context.memberFunctions.reserve(memberCount);
    combined.functions.reserve(functionCount);
    combined.memberFunctions.reserve(memberCount);
    combined.context.comments.reserve(commentCount);
    combined.context.pages.reserve(pageCount);

    // Keys depend only on the declarations of all inputs, so files need not wait for each other.
    std::vector<KeyedCallables> callables(contexts.size());
    {
        core::profile::Timer const timer("merge: callable keys");
        core::parallelFor(contexts.size(), [&](std::size_t index) {
            callables[index] = keyedCallables(contexts[index], aliases, owners, types);
        });
    }

    for (auto const& [source, keyed] : std::views::zip(contexts, callables)) {
        combined.context.namedTypes.insert(source.namedTypes.begin(), source.namedTypes.end());
        combined.context.scopeBindings.append_range(source.scopeBindings);
        mergeNamespaces(source, combined.context, combined.namespaces);
        mergeNamedEntities(source.classes, combined.context.classes, combined.classes);
        mergeNamedEntities(source.structs, combined.context.structs, combined.structs);
        mergeNamedEntities(source.unions, combined.context.unions, combined.unions);
        mergeNamedEntities(source.concepts, combined.context.concepts, combined.concepts);
        mergeNamedEntities(source.enums, combined.context.enums, combined.enums);
        mergeNamedEntities(source.typeAliases, combined.context.typeAliases, combined.aliases);
        auto const variables = withRecordOwners(source.variables, owners);
        auto const& sourceVariables = variables.has_value() ? *variables : source.variables;
        mergeNamedEntities(sourceVariables, combined.context.variables, combined.variables);
        mergeNamedEntities(source.files, combined.context.files, combined.files);
        mergeNamedEntities(source.macros, combined.context.macros, combined.macros);
        mergeNamedEntities(source.modules, combined.context.modules, combined.modules);
        combined.context.imports.append_range(source.imports);
        combined.context.compileTimeConstructs.append_range(source.compileTimeConstructs);

        for (auto& [function, key] : keyed.functions)
            mergeCallable(std::move(function), combined.context.functions, combined.functions, std::move(key), false);

        for (auto& [member, key, inClass] : keyed.members) {
            mergeCallable(
                std::move(member), combined.context.memberFunctions, combined.memberFunctions, std::move(key), inClass
            );
        }

        mergeComments(source, combined.context);
        combined.context.pages.append_range(source.pages);
    }

    auto& context = combined.context;

    for (auto& variable : context.variables) {
        if (!variable.className.empty())
            continue;

        auto const owner = splitOwner(variable.name).first;
        if (!owner.empty() && records.contains(owner)) {
            variable.className = std::string(owner);
            variable.isStatic = true;
        }
    }

    includes::resolve(context.files);
    specializations::link(context);
    {
        core::profile::Timer const timer("record relationships");
        resolveRecordRelationships(context);
    }
    if (resolveDocs) {
        core::profile::Timer const timer("documentation resolution");
        resolveDocumentation(context);
    }

    if (distributeGroupDocs) {
        // Group byte ranges are local to an input context, including when source text has no file name.
        // Defer copies so a group's inherited text cannot become another group's donor.
        std::vector<std::pair<std::optional<Document>*, Document const*>> copies;
        for (auto const& source : contexts) {
            std::map<std::pair<std::filesystem::path, std::size_t>, detail::MemberGroupDocs> groups;
            auto const add = [&](auto const& callable, auto& merged, auto const& index) {
                if (not callable.memberGroupLocation.has_value())
                    return;

                auto const& range = *callable.memberGroupLocation;
                auto const location = std::ranges::find_if(callable.locations, [&](SourceRange const& occurrence) {
                    return occurrence.file == range.file
                        && occurrence.start.byte >= range.start.byte
                        && occurrence.start.byte < range.end.byte;
                });
                if (location == callable.locations.end())
                    return;

                auto& doc = merged[index.at(callable_identity::canonicalKey(callable, types)).position].doc;
                auto& group = groups[{range.file, range.start.byte}];
                if (not doc.has_value()) {
                    group.undocumented.push_back(&doc);
                } else if (group.donor == nullptr || location->start.byte < group.donorByte) {
                    group.donor = &*doc;
                    group.donorByte = location->start.byte;
                }
            };

            // Look callables up under the same canonical identity they were merged with.
            for (auto const& original : source.functions) {
                if (not original.memberGroupLocation.has_value())
                    continue;

                auto const function = canonicalFunction(original, aliases);
                if (auto owner = owners.recordOf(function)) {
                    add(
                        asMemberFunction(function, std::move(*owner)), context.memberFunctions, combined.memberFunctions
                    );
                } else {
                    add(function, context.functions, combined.functions);
                }
            }

            for (auto const& member : source.memberFunctions) {
                if (member.memberGroupLocation.has_value())
                    add(canonicalMember(member, aliases), context.memberFunctions, combined.memberFunctions);
            }

            for (auto const& [start, group] : groups) {
                if (group.donor != nullptr) {
                    for (auto* recipient : group.undocumented)
                        copies.emplace_back(recipient, group.donor);
                }
            }
        }

        for (auto const& [recipient, donor] : copies) {
            if (not recipient->has_value()) {
                *recipient = *donor;
                (*recipient)->inheritedFromMemberGroup = true;
            }
        }
    }

    spdlog::debug(
        kMergedContextsLog,
        context.namespaces.size(),
        context.classes.size(),
        context.structs.size(),
        context.functions.size(),
        context.memberFunctions.size()
    );

    return std::move(context);
} catch (std::exception const& error) {
    return std::unexpected(std::format(kMergeContextsError, error.what()));
} catch (...) {
    return std::unexpected(kUnknownMergeError);
}

}  // namespace vibe
