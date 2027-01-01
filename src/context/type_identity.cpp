#include "context/type_identity.hpp"

#include "analysis/type_ref.hpp"
#include "core/constants.hpp"
#include "core/types.hpp"
#include "util/ranges.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <format>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vibe::type_identity {
namespace {

using analysis::TypeRef;
using Bindings = std::unordered_map<std::string, TypeRef>;

constexpr auto kScopeDelimiter = constants::kNamespaceDelimiter;
constexpr auto kPlaceholderMarker = '$';
constexpr auto kArrowOperator = "->";
constexpr auto kMaxDepth = 32u;

std::string
collapseSpaces(std::string_view text)
{
    std::string result;
    for (auto const character : text) {
        if (std::isspace(static_cast<unsigned char>(character)) != 0) {
            if (!result.empty() && result.back() != ' ')
                result += ' ';
        } else {
            result += character;
        }
    }

    if (!result.empty() && result.back() == ' ')
        result.pop_back();

    return result;
}

/**
 * @brief The text after the last `::`, even inside template arguments; rewriting what precedes a name keeps it.
 *
 * @param name A name, qualified or not
 * @return The part of @p name after its last `::`, or all of it
 */
std::string_view
lastSpelledComponent(std::string_view name)
{
    auto const separator = name.rfind(kScopeDelimiter);

    return separator == std::string_view::npos ? name : name.substr(separator + kScopeDelimiter.size());
}

std::string
placeholderName(std::size_t index)
{
    return std::format("{}{}", kPlaceholderMarker, index + 1);
}

/**
 * @brief Replaces whole identifiers in @p text, except names after `::`, `.`, or `->`.
 *
 * @param text The text to rewrite
 * @param replacement The new spelling of an identifier, or nothing to keep it
 * @return The rewritten text
 */
std::string
replaceWords(std::string_view text, auto const& replacement)
{
    auto const isWordCharacter = [](char character) {
        return std::isalnum(static_cast<unsigned char>(character)) != 0 || character == '_';
    };
    std::string result;
    for (auto index = 0uz; index < text.size();) {
        if (!isWordCharacter(text[index])) {
            result += text[index++];
            continue;
        }

        // Identifiers and numeric literals are both whole words; only identifiers have replacements.
        auto const start = index;
        while (index < text.size() && isWordCharacter(text[index]))
            ++index;

        auto const word = text.substr(start, index - start);
        auto const before = text.substr(0, start);
        auto const member =
            before.ends_with(kScopeDelimiter) || before.ends_with('.') || before.ends_with(kArrowOperator);
        auto const replaced = member ? std::nullopt : replacement(word);
        result += replaced.has_value() ? std::string_view(*replaced) : word;
    }

    return result;
}

/**
 * @brief Whether a type is exactly one template parameter placeholder, such as `$1`.
 */
bool
isPlaceholder(TypeRef const& type)
{
    return !type.global
        && type.opaque.empty()
        && type.components.size() == 1
        && !type.components.front().hasArgs
        && type.components.front().name.starts_with(kPlaceholderMarker)
        && type.pointers.empty()
        && type.reference == TypeRef::Reference::None
        && !type.baseConst
        && !type.baseVolatile;
}

Bindings
positional(std::vector<TemplateParameter> const& templateParams, std::span<TypeRef const> arguments = {})
{
    Bindings bindings;
    for (auto const [index, parameter] : std::views::enumerate(templateParams)) {
        if (parameter.name.empty())
            continue;

        if (index < arguments.size()) {
            bindings.emplace(parameter.name, arguments[index]);
            continue;
        }

        TypeRef placeholder;
        placeholder.components.push_back({.name = placeholderName(index)});
        bindings.emplace(parameter.name, std::move(placeholder));
    }

    return bindings;
}

/**
 * @brief Applies the qualifiers written on a name to the type that name stands for.
 */
TypeRef
withWrittenQualifiers(TypeRef base, TypeRef const& written)
{
    if (base.reference == TypeRef::Reference::None) {
        if (base.pointers.empty()) {
            base.baseConst = base.baseConst || written.baseConst;
            base.baseVolatile = base.baseVolatile || written.baseVolatile;
        } else if (written.baseConst) {
            // `using Pointer = int*; Pointer const` is a const pointer, not a pointer to const.
            base.pointers.back() = true;
        }
    }

    base.pointers.append_range(written.pointers);
    if (written.reference != TypeRef::Reference::None) {
        auto const lvalue =
            written.reference == TypeRef::Reference::LValue || base.reference == TypeRef::Reference::LValue;
        base.reference = lvalue ? TypeRef::Reference::LValue : TypeRef::Reference::RValue;
    }

    base.pack = written.pack;
    base.alias.reset();
    base.byName = false;

    return base;
}

/**
 * @brief The written type renamed to the qualified name @p name, keeping its template arguments.
 */
TypeRef
qualifiedAs(TypeRef const& written, std::string_view name)
{
    TypeRef result = written;
    result.components.clear();
    result.global = true;
    for (auto const part : std::views::split(name, kScopeDelimiter)) {
        if (!part.empty())
            result.components.push_back({.name = std::string(part.begin(), part.end())});
    }

    auto const offset = result.components.size() - std::min(result.components.size(), written.components.size());
    for (auto&& [into, from] : std::views::zip(result.components | std::views::drop(offset), written.components)) {
        into.args = from.args;
        into.hasArgs = from.hasArgs;
    }

    result.alias.reset();
    result.byName = false;

    return result;
}

TypeRef
unresolved(TypeRef type)
{
    type.global = false;
    type.alias.reset();
    type.byName = false;

    return type;
}

}  // namespace

std::vector<std::string_view>
splitQualified(std::string_view name)
{
    std::vector<std::string_view> parts;
    auto depth = 0;
    auto start = 0uz;
    for (auto index = 0uz; index < name.size(); ++index) {
        if (name[index] == '<') {
            ++depth;
        } else if (name[index] == '>' && depth > 0) {
            --depth;
        } else if (depth == 0 && name.substr(index).starts_with(kScopeDelimiter)) {
            if (index > start)
                parts.push_back(name.substr(start, index - start));

            start = index + kScopeDelimiter.size();
            ++index;
        }
    }

    if (start < name.size())
        parts.push_back(name.substr(start));

    return parts;
}

std::size_t
lastScopeSeparator(std::string_view name)
{
    auto depth = 0;
    auto separator = std::string_view::npos;
    for (auto index = 0uz; index < name.size(); ++index) {
        if (name[index] == '<') {
            ++depth;
        } else if (name[index] == '>' && depth > 0) {
            --depth;
        } else if (depth == 0 && name.substr(index).starts_with(kScopeDelimiter)) {
            separator = index;
            ++index;
        }
    }

    return separator;
}

std::string_view
enclosingScope(std::string_view name)
{
    auto const separator = lastScopeSeparator(name);
    return separator == std::string_view::npos ? std::string_view{} : name.substr(0, separator);
}

std::vector<std::string_view>
enclosingScopes(std::string_view scope)
{
    std::vector scopes{scope};
    while (!scopes.back().empty())
        scopes.push_back(enclosingScope(scopes.back()));

    return scopes;
}

std::string_view
baseName(std::string_view name)
{
    auto const separator = lastScopeSeparator(name);
    auto const last = separator == std::string_view::npos ? name : name.substr(separator + kScopeDelimiter.size());

    return last.substr(0, last.find('<'));
}

/**
 * @brief The lookup and expansion steps, with access to the normalizer's indexes.
 */
struct TypeNormalizer::Impl {
    /**
     * @brief Result of looking up one qualified name.
     */
    struct Lookup {
        /**
         * @brief Whether the name was found, or is ambiguous and must not be looked up further out.
         */
        bool found{};

        /**
         * @brief The canonical type, when found.
         */
        TypeRef type;
    };

    TypeNormalizer const& self;

    template <typename Entry>
    static bool
    isUnanimous(std::vector<Entry const*> const& entries, auto const& key)
    {
        return std::ranges::all_of(entries, [&](Entry const* entry) { return key(*entry) == key(*entries.front()); });
    }

    /**
     * @brief The namespace or namespace alias that @p target names when written in @p scope.
     */
    [[nodiscard]] std::optional<std::string>
    namespaceNamed(std::string_view target, std::string_view scope) const
    {
        auto const known = [&](std::string const& name) {
            return self.namespaces_.contains(name) || self.namespaceAliases_.contains(name);
        };
        if (target.starts_with(kScopeDelimiter)) {
            auto absolute = std::string(target);
            return known(absolute) ? std::optional(std::move(absolute)) : std::nullopt;
        }

        // As in C++ lookup, the innermost enclosing scope that declares the name wins.
        for (;; scope = enclosingScope(scope)) {
            auto candidate = std::format("{}{}{}", scope, kScopeDelimiter, target);
            if (known(candidate))
                return candidate;

            if (scope.empty())
                return std::nullopt;
        }
    }

    [[nodiscard]] std::optional<std::string>
    namespaceAliasTarget(std::string_view alias) const
    {
        auto const found = self.namespaceAliases_.find(alias);
        if (found == self.namespaceAliases_.end())
            return std::nullopt;

        std::optional<std::string> target;
        for (auto const* binding : found->second) {
            auto resolved = namespaceNamed(binding->target, binding->scope);
            if (!resolved.has_value() || (target.has_value() && *target != *resolved))
                return std::nullopt;

            target = std::move(resolved);
        }

        return target;
    }

    /**
     * @brief Looks up @p head in the namespaces that using-directives visible from @p scope nominate.
     *
     * Directives apply only after ordinary lookup fails. When they find different types, the name is ambiguous.
     */
    [[nodiscard]] Lookup
    lookupThroughDirectives(std::string_view head, std::string_view scope, TypeRef const& written, unsigned depth) const
    {
        auto const isVisible = [&](Directive const& directive) {
            return directive.scope.empty()
                || scope == directive.scope
                || (scope.starts_with(directive.scope)
                    && scope.substr(directive.scope.size()).starts_with(kScopeDelimiter));
        };

        std::optional<TypeRef> result;
        for (auto const& directive : self.nominations_ | std::views::filter(isVisible)) {
            auto const name =
                withoutNamespaceAliases(std::format("{}{}{}", directive.nominated, kScopeDelimiter, head));
            auto found = lookupWithInlineNamespaces(name, written, scope, depth);
            if (!found.found)
                continue;

            if (result.has_value() && result->text() != found.type.text())
                return {.found = true, .type = unresolved(written)};

            result = std::move(found.type);
        }

        return {.found = result.has_value(), .type = result.value_or(written)};
    }

    /**
     * @brief Rewrites a leading namespace alias in a qualified name to the namespace it names.
     */
    [[nodiscard]] std::string
    withoutNamespaceAliases(std::string name) const
    {
        if (self.namespaceAliases_.empty())
            return name;

        for (auto depth = 0u; depth < kMaxDepth; ++depth) {
            auto replaced = false;
            for (auto end = name.find(kScopeDelimiter, kScopeDelimiter.size()); end != std::string::npos;
                 end = name.find(kScopeDelimiter, end + kScopeDelimiter.size())) {
                if (auto const target = namespaceAliasTarget(std::string_view(name).substr(0, end))) {
                    name = *target + name.substr(end);
                    replaced = true;
                    break;
                }
            }

            if (!replaced)
                break;
        }

        return name;
    }

    /**
     * @brief Binds the parameters of the class templates that own @p name to the arguments written on them.
     *
     * Binding is safe for a class template without scanned specializations, or when the arguments are the
     * enclosing parameters themselves, as in `Box<U>::value_type` inside `Box`. Otherwise a specialization
     * might declare the member differently, so the arguments stay unbound.
     */
    [[nodiscard]] std::optional<Bindings>
    ownerArguments(std::string const& name, TypeRef const& written) const
    {
        auto const parts = splitQualified(name);
        auto const& components = written.components;
        if (components.size() > parts.size())
            return std::nullopt;

        auto const offset = parts.size() - components.size();
        Bindings bindings;
        std::string prefix;
        for (auto index = 0uz; index + 1 < parts.size(); ++index) {
            prefix += kScopeDelimiter;
            prefix += parts[index];
            if (index < offset || !components[index - offset].hasArgs)
                continue;

            auto const& args = components[index - offset].args;
            auto const record = self.recordParams_.find(prefix);
            if (record == self.recordParams_.end())
                return std::nullopt;

            auto const& params = *record->second;
            auto const dependent = std::ranges::all_of(args, isPlaceholder);
            if (params.size() != args.size()
                || std::ranges::any_of(params, &TemplateParameter::isPack)
                || (self.specialized_.contains(prefix) && !dependent))
                return std::nullopt;

            for (auto const& [parameter, arg] : std::views::zip(params, args)) {
                if (!parameter.name.empty())
                    bindings[parameter.name] = arg;
            }
        }

        return bindings;
    }

    /**
     * @brief A scanned record spelled as a type, with its template parameters as positional placeholders.
     *
     * The primary template `::api::Box` becomes `::api::Box<$1>`, a partial specialization `::api::Box<T*>`
     * becomes `::api::Box<$1*>`, and a non-template record keeps its qualified name.
     */
    [[nodiscard]] TypeRef
    recordType(std::string_view record, unsigned depth) const
    {
        static constexpr auto kUnnamedPrefix = "vibe_unnamed_";
        static constexpr auto kPackExpansion = "...";

        std::vector<TemplateParameter> params;
        std::string prefix;
        std::string written;
        for (auto const part : splitQualified(record)) {
            prefix += kScopeDelimiter;
            prefix += part;
            written += kScopeDelimiter;
            written += part;
            auto const found = self.recordParams_.find(prefix);
            if (found == self.recordParams_.end())
                continue;

            auto const isPrimary = !part.contains('<') && !found->second->empty();
            if (isPrimary)
                written += '<';

            for (auto const& parameter : *found->second) {
                auto named = parameter;
                if (named.name.empty())
                    named.name = std::format("{}{}", kUnnamedPrefix, params.size());

                if (isPrimary)
                    written += std::format("{}{}, ", named.name, parameter.isPack ? kPackExpansion : "");

                params.push_back(std::move(named));
            }

            if (isPrimary) {
                written.resize(written.size() - 2);
                written += '>';
            }
        }

        auto const parsed = analysis::parseType(written);
        if (!parsed.has_value()) {
            TypeRef opaque;
            opaque.opaque = written;
            return opaque;
        }

        return normalize(*parsed, enclosingScope(written), positional(params), depth + 1);
    }

    /**
     * @brief The type a bare class template name means inside that class, or inside one of its specializations.
     *
     * Inside `template <class T> struct Box`, `Box` means `Box<T>`; inside `Box<int>`, it means `Box<int>`.
     */
    [[nodiscard]] std::optional<TypeRef>
    injectedClassName(std::string const& name, std::string_view scope, unsigned depth) const
    {
        auto const primary = self.recordParams_.find(name);
        if (primary == self.recordParams_.end() || (primary->second->empty() && !self.specialized_.contains(name)))
            return std::nullopt;

        for (auto current = scope; !current.empty(); current = enclosingScope(current)) {
            auto const isSpecialization = current != name
                && enclosingScope(current) == enclosingScope(name)
                && baseName(current) == baseName(name)
                && self.recordParams_.contains(current);
            if (current == name || isSpecialization)
                return recordType(current, depth + 1);
        }

        return std::nullopt;
    }

    [[nodiscard]] Lookup
    expandAlias(
        std::vector<TypeAlias const*> const& aliases,
        std::string const& name,
        TypeRef const& written,
        unsigned depth
    ) const
    {
        auto const sameAlias = [](TypeAlias const& alias) {
            return std::pair{alias.targetType, alias.templateParams.size()};
        };
        if (!isUnanimous(aliases, sameAlias))
            return {.found = true, .type = unresolved(written)};

        auto const& alias = *aliases.front();
        auto const target = analysis::parseType(alias.targetType);
        auto const isPack = std::ranges::any_of(alias.templateParams, &TemplateParameter::isPack);
        auto const& args = written.args();

        // Packs and extra arguments need more than substitution.
        if (!target.has_value() || isPack || args.size() > alias.templateParams.size())
            return {.found = true, .type = qualifiedAs(written, name)};

        // Inside a class template the class's parameters keep their positions, as in a member's signature.
        // An owner written with arguments, as in `Box<U>::value_type`, binds them instead.
        auto const aliasScope = enclosingScope(name);
        auto bindings = positional(self.recordTemplateParams(aliasScope));
        auto const owners = std::span(written.components).first(written.components.size() - 1);
        if (std::ranges::any_of(owners, &TypeRef::Component::hasArgs)) {
            auto const arguments = ownerArguments(name, written);
            if (!arguments.has_value())
                return {.found = true, .type = qualifiedAs(written, name)};

            for (auto const& [parameter, argument] : *arguments)
                bindings[parameter] = argument;
        }

        for (auto const [index, parameter] : std::views::enumerate(alias.templateParams)) {
            if (index < args.size()) {
                bindings[parameter.name] = args[index];
                continue;
            }

            auto const fallback = analysis::parseType(parameter.defaultValue);
            if (parameter.defaultValue.empty() || !fallback.has_value())
                return {.found = true, .type = qualifiedAs(written, name)};

            bindings[parameter.name] = normalize(*fallback, aliasScope, bindings, depth + 1);
        }

        return {
            .found = true, .type = withWrittenQualifiers(normalize(*target, aliasScope, bindings, depth + 1), written)
        };
    }

    [[nodiscard]] Lookup
    importedType(std::vector<Context::ScopeBinding const*> const& imports, TypeRef const& written, unsigned depth) const
    {
        std::optional<TypeRef> result;
        for (auto const* binding : imports) {
            auto target = analysis::parseType(binding->target);
            if (!target.has_value() || target->components.empty())
                return {.found = true, .type = unresolved(written)};

            target->components.back().args = written.components.back().args;
            target->components.back().hasArgs = written.components.back().hasArgs;
            auto resolved = withWrittenQualifiers(normalize(*target, binding->scope, {}, depth + 1), written);
            if (result.has_value() && result->text() != resolved.text())
                return {.found = true, .type = unresolved(written)};

            result = std::move(resolved);
        }

        return {.found = result.has_value(), .type = result.value_or(written)};
    }

    [[nodiscard]] Lookup
    lookup(std::string const& name, TypeRef const& written, std::string_view scope, unsigned depth) const
    {
        if (auto const found = self.aliases_.find(name); found != self.aliases_.end())
            return expandAlias(found->second, name, written, depth);

        if (self.types_.contains(name)) {
            if (!written.components.back().hasArgs) {
                if (auto injected = injectedClassName(name, scope, depth))
                    return {.found = true, .type = withWrittenQualifiers(std::move(*injected), written)};
            }

            return {.found = true, .type = qualifiedAs(written, name)};
        }

        if (auto const found = self.usingDeclarations_.find(name); found != self.usingDeclarations_.end())
            return importedType(found->second, written, depth);

        return {};
    }

    [[nodiscard]] Lookup
    lookupWithInlineNamespaces(
        std::string const& name,
        TypeRef const& written,
        std::string_view scope,
        unsigned depth
    ) const
    {
        if (auto result = lookup(name, written, scope, depth); result.found)
            return result;

        for (auto const* binding : self.inlineNamespaces_) {
            auto const prefix = std::format("{}{}", binding->scope, kScopeDelimiter);
            if (!name.starts_with(prefix)
                || name.substr(prefix.size()).starts_with(binding->name + std::string(kScopeDelimiter)))
                continue;

            if (auto result = lookup(
                    binding->target + name.substr(prefix.size() - kScopeDelimiter.size()), written, scope, depth
                );
                result.found)
                return result;
        }

        return {};
    }

    [[nodiscard]] TypeRef
    normalize(TypeRef type, std::string_view scope, Bindings const& bindings, unsigned depth) const
    {
        if (depth > kMaxDepth)
            return type;

        if (type.isValue) {
            if (auto const found = bindings.find(collapseSpaces(type.opaque)); found != bindings.end())
                type.opaque = found->second.text();

            return type;
        }

        // Function and array types stay as text, but the template parameters they mention are still renamed.
        if (!type.opaque.empty()) {
            type.opaque = replaceWords(type.opaque, [&](std::string_view word) -> std::optional<std::string> {
                auto const found = bindings.find(std::string(word));
                return found == bindings.end() ? std::nullopt : std::optional(found->second.text());
            });

            return type;
        }

        if (type.components.empty())
            return type;

        if (!type.global && !type.components.front().hasArgs) {
            auto const& front = type.components.front();
            if (front.name.starts_with(kPlaceholderMarker))
                return type;

            if (auto const found = bindings.find(front.name); found != bindings.end()) {
                auto const& bound = found->second;
                if (type.components.size() == 1)
                    return withWrittenQualifiers(bound, type);

                auto const isScannedType = bound.global
                    && bound.opaque.empty()
                    && bound.pointers.empty()
                    && bound.reference == TypeRef::Reference::None;
                if (!isScannedType) {
                    // A dependent name such as `T::value_type` keeps its nested part as written.
                    TypeRef dependent = type;
                    dependent.components.front().name = bound.text();
                    for (auto& component : dependent.components | std::views::drop(1)) {
                        for (auto& arg : component.args)
                            arg = normalize(std::move(arg), scope, bindings, depth + 1);
                    }

                    return dependent;
                }

                // `C::value_type` with `C` bound to a scanned type continues lookup inside that type.
                auto nested = bound.components;
                nested.append_range(type.components | std::views::drop(1));
                type.components = std::move(nested);
                type.global = true;
            }
        }

        for (auto& component : type.components) {
            for (auto& arg : component.args)
                arg = normalize(std::move(arg), scope, bindings, depth + 1);
        }

        auto const head = type.head();
        if (!self.lastComponents_.contains(lastSpelledComponent(head)))
            return unresolved(std::move(type));

        if (type.global) {
            auto const name = withoutNamespaceAliases(std::format("{}{}", kScopeDelimiter, head));
            if (auto result = lookupWithInlineNamespaces(name, type, scope, depth); result.found)
                return std::move(result.type);
        } else {
            for (auto current = scope;; current = enclosingScope(current)) {
                auto const name = withoutNamespaceAliases(std::format("{}{}{}", current, kScopeDelimiter, head));
                if (auto result = lookupWithInlineNamespaces(name, type, scope, depth); result.found)
                    return std::move(result.type);

                if (current.empty())
                    break;
            }
        }

        if (auto result = lookupThroughDirectives(head, type.global ? std::string_view{} : scope, type, depth);
            result.found)
            return std::move(result.type);

        return unresolved(std::move(type));
    }
};

TypeNormalizer::TypeNormalizer(std::span<Context const> contexts)
{
    for (auto const& context : contexts)
        add(context);

    finishIndex();
}

TypeNormalizer::TypeNormalizer(Context const& context)
{
    add(context);
    finishIndex();
}

void
TypeNormalizer::finishIndex()
{
    auto const index = [&](std::string const& name) { lastComponents_.emplace(lastSpelledComponent(name)); };
    std::ranges::for_each(types_, index);
    std::ranges::for_each(aliases_ | std::views::keys, index);
    std::ranges::for_each(usingDeclarations_ | std::views::keys, index);

    nominations_ = directives_
        | util::ranges::filterMap([&](Context::ScopeBinding const* binding) {
                       return Impl{.self = *this}
                           .namespaceNamed(binding->target, binding->scope)
                           .transform([&](std::string nominated) {
                               return Directive{.scope = binding->scope, .nominated = std::move(nominated)};
                           });
                   })
        | std::ranges::to<std::vector>();
}

void
TypeNormalizer::add(Context const& context)
{
    for (auto const& alias : context.typeAliases) {
        if (!alias.name.empty())
            aliases_[alias.name].push_back(&alias);
    }

    auto const addTypes = [&](auto const& entities) {
        for (auto const& entity : entities) {
            if (!entity.name.empty())
                types_.insert(entity.name);
        }
    };
    auto const addRecords = [&](auto const& records) {
        addTypes(records);
        for (auto const& record : records) {
            if (record.name.empty())
                continue;

            recordParams_.try_emplace(record.name, &record.templateParams);
            if (record.name.ends_with('>')) {
                auto primary =
                    std::format("{}{}{}", enclosingScope(record.name), kScopeDelimiter, baseName(record.name));
                specialized_.insert(std::move(primary));
            }
        }
    };
    addRecords(context.classes);
    addRecords(context.structs);
    addRecords(context.unions);
    addTypes(context.enums);
    addTypes(context.concepts);
    namespaces_.insert_range(context.namespaces | std::views::transform(&Namespace::name));

    for (auto const& binding : context.scopeBindings) {
        auto name = std::format("{}{}{}", binding.scope, kScopeDelimiter, binding.name);
        if (binding.namespaceDirective || binding.inlineNamespace) {
            if (!indexedNamespaces_.insert(std::format("{} {} {}", binding.inlineNamespace, name, binding.target))
                     .second)
                continue;

            (binding.namespaceDirective ? directives_ : inlineNamespaces_).push_back(&binding);
        } else if (binding.namespaceAlias) {
            namespaceAliases_[std::move(name)].push_back(&binding);
        } else {
            usingDeclarations_[std::move(name)].push_back(&binding);
        }
    }
}

std::string
TypeNormalizer::type(TypeSpelling type, ScopeName scope, std::vector<TemplateParameter> const& templateParams) const
{
    auto const normalized = typeRef(type, scope, templateParams);
    return normalized.has_value() ? normalized->text() : collapseSpaces(type);
}

std::string
TypeNormalizer::parameterType(
    TypeSpelling type,
    ScopeName scope,
    std::vector<TemplateParameter> const& templateParams
) const
{
    auto const normalized = parameterTypeRef(type, scope, templateParams);
    return normalized.has_value() ? normalized->text() : collapseSpaces(type);
}

std::optional<TypeRef>
TypeNormalizer::typeRef(
    TypeSpelling type,
    ScopeName scope,
    std::vector<TemplateParameter> const& templateParams,
    std::span<TypeRef const> arguments
) const
{
    auto const parsed = analysis::parseType(type);
    if (!parsed.has_value())
        return std::nullopt;

    return Impl{.self = *this}.normalize(*parsed, scope, positional(templateParams, arguments), 0);
}

std::optional<TypeRef>
TypeNormalizer::parameterTypeRef(
    TypeSpelling type,
    ScopeName scope,
    std::vector<TemplateParameter> const& templateParams,
    std::span<TypeRef const> arguments
) const
{
    auto normalized = typeRef(type, scope, templateParams, arguments);
    if (normalized.has_value() && normalized->reference == TypeRef::Reference::None) {
        if (normalized->pointers.empty()) {
            normalized->baseConst = false;
            normalized->baseVolatile = false;
        } else {
            normalized->pointers.back() = false;
        }
    }

    return normalized;
}

std::string
TypeNormalizer::expression(std::string_view expression, std::vector<TemplateParameter> const& templateParams)
{
    return replaceWords(collapseSpaces(expression), [&](std::string_view word) -> std::optional<std::string> {
        auto const parameter = std::ranges::find(templateParams, word, &TemplateParameter::name);
        if (parameter == templateParams.end())
            return std::nullopt;

        return placeholderName(static_cast<std::size_t>(parameter - templateParams.begin()));
    });
}

std::vector<TemplateParameter>
TypeNormalizer::recordTemplateParams(std::string_view record) const
{
    std::vector<TemplateParameter> params;
    std::string prefix;
    for (auto const part : splitQualified(record)) {
        prefix += kScopeDelimiter;
        prefix += part;
        if (auto const found = recordParams_.find(prefix); found != recordParams_.end())
            params.append_range(*found->second);
    }

    return params;
}

std::string
TypeNormalizer::recordKey(std::string_view record) const
{
    return Impl{.self = *this}.recordType(record, 0).text();
}

std::string
TypeNormalizer::ownerKey(std::string_view owner, std::vector<TemplateParameter> const& ownerTemplateParams) const
{
    // Template arguments are looked up from the scope that encloses the owner.
    return type(TypeSpelling{owner}, ScopeName{enclosingScope(owner)}, ownerTemplateParams);
}

}  // namespace vibe::type_identity
