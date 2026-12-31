#include "context/specializations.hpp"

#include "analysis/type_ref.hpp"
#include "context/callable_identity.hpp"
#include "context/detail/specializations_types.hpp"
#include "context/type_identity.hpp"
#include "core/constants.hpp"
#include "core/types.hpp"

#include <algorithm>
#include <cstddef>
#include <format>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace vibe::specializations {
namespace {

using analysis::TypeRef;
using Bindings = std::unordered_map<std::string, TypeRef>;

constexpr auto kExplicitSpecialization = "explicit-specialization";
constexpr auto kExplicitInstantiation = "explicit-instantiation";
constexpr auto kExplicitInstantiationDeclaration = "explicit-instantiation-declaration";
constexpr auto kOperatorPrefix = "operator";
constexpr auto kScopeDelimiter = constants::kNamespaceDelimiter;
constexpr auto kPlaceholderMarker = '$';

/**
 * @brief Whether a type is a bare template parameter placeholder, possibly with qualifiers, as in `$1 const&`.
 */
bool
isPlaceholder(TypeRef const& type)
{
    return !type.global
        && type.opaque.empty()
        && type.components.size() == 1
        && !type.components.front().hasArgs
        && type.components.front().name.starts_with(kPlaceholderMarker);
}

/**
 * @brief Binds a placeholder to a type, or checks that an earlier binding agrees.
 */
bool
canBind(std::string const& placeholder, TypeRef value, Bindings& bindings)
{
    value.pack = false;
    value.alias.reset();
    value.byName = false;
    auto const [entry, inserted] = bindings.try_emplace(placeholder, value);

    return inserted || entry->second.text() == value.text();
}

/**
 * @brief Deduces placeholders in @p pattern so that it equals @p concrete, as template argument deduction would.
 *
 * A placeholder written with qualifiers, such as `$1 const*`, matches a type that has at least those qualifiers
 * and binds to the rest. Opaque types, such as function types, must be spelled the same.
 */
bool
matchesPattern(TypeRef const& pattern, TypeRef const& concrete, Bindings& bindings)
{
    if (pattern.isValue || concrete.isValue) {
        if (pattern.isValue && pattern.opaque.starts_with(kPlaceholderMarker))
            return canBind(pattern.opaque, concrete, bindings);

        return pattern.text() == concrete.text();
    }

    if (isPlaceholder(pattern)) {
        TypeRef value = concrete;
        if (pattern.reference != TypeRef::Reference::None) {
            if (value.reference != pattern.reference)
                return false;

            value.reference = TypeRef::Reference::None;
        }

        if (value.pointers.size() < pattern.pointers.size())
            return false;

        auto const offset = value.pointers.size() - pattern.pointers.size();
        if (!std::ranges::equal(pattern.pointers, value.pointers | std::views::drop(offset)))
            return false;

        value.pointers.resize(offset);
        if (pattern.baseConst || pattern.baseVolatile) {
            if (value.pointers.empty()) {
                if ((pattern.baseConst && !value.baseConst) || (pattern.baseVolatile && !value.baseVolatile))
                    return false;

                value.baseConst = value.baseConst && !pattern.baseConst;
                value.baseVolatile = value.baseVolatile && !pattern.baseVolatile;
            } else {
                // `$1 const` after removing the pattern's pointers must match a const pointer.
                if (pattern.baseVolatile || !value.pointers.back())
                    return false;

                value.pointers.back() = false;
            }
        }

        return canBind(pattern.components.front().name, std::move(value), bindings);
    }

    if (!pattern.opaque.empty() || !concrete.opaque.empty())
        return pattern.text() == concrete.text();

    if (pattern.global != concrete.global
        || pattern.components.size() != concrete.components.size()
        || pattern.baseConst != concrete.baseConst
        || pattern.baseVolatile != concrete.baseVolatile
        || pattern.pointers != concrete.pointers
        || pattern.reference != concrete.reference
        || pattern.pack != concrete.pack)
        return false;

    for (auto const& [lhs, rhs] : std::views::zip(pattern.components, concrete.components)) {
        if (lhs.name != rhs.name || lhs.hasArgs != rhs.hasArgs || lhs.args.size() != rhs.args.size())
            return false;

        for (auto const& [left, right] : std::views::zip(lhs.args, rhs.args)) {
            if (!matchesPattern(left, right, bindings))
                return false;
        }
    }

    return true;
}

using detail::SpecializedName;

SpecializedName
specializedName(std::string_view owner, std::string_view name, type_identity::TypeNormalizer const& types)
{
    SpecializedName result;
    for (auto const part : type_identity::splitQualified(owner)) {
        result.owner += kScopeDelimiter;
        result.owner += part.substr(0, part.find('<'));
    }

    if (owner.contains('<')) {
        if (auto const written = types.typeRef(
                type_identity::TypeSpelling{owner}, ScopeName{type_identity::enclosingScope(owner)}, {}
            )) {
            result.classArgs.append_range(
                written->components
                | std::views::transform([](auto const& component) -> auto const& { return component.args; })
                | std::views::join
            );
        }
    }

    // `operator<` and `operator<<` contain `<` without template arguments.
    if (name.ends_with('>') && !name.starts_with(kOperatorPrefix)) {
        result.name = std::string(name.substr(0, name.find('<')));
        if (auto const written = types.typeRef(type_identity::TypeSpelling{name}, ScopeName{owner}, {});
            written.has_value() && !written->components.empty())
            result.explicitArgs = written->components.back().args;
    } else {
        result.name = std::string(name);
    }

    return result;
}

/**
 * @brief Whether @p specialization is an explicit specialization of the template @p primary.
 */
template <typename Specialization, typename Primary>
bool
isSpecializationOf(
    Specialization const& specialization,
    SpecializedName const& written,
    Primary const& primary,
    type_identity::TypeNormalizer const& types
)
{
    auto const primaryScope = callable_identity::signatureScope(primary);
    auto templateParams = types.recordTemplateParams(primaryScope);
    if (templateParams.size() != written.classArgs.size()
        || written.explicitArgs.size() > primary.templateParams.size()
        || primary.parameters.size() != specialization.parameters.size()
        || primary.isConst != specialization.isConst
        || primary.qualifiers.refQualifier != specialization.qualifiers.refQualifier
        || primary.qualifiers.isVariadic != specialization.qualifiers.isVariadic)
        return false;

    templateParams.append_range(primary.templateParams);
    auto known = written.classArgs;
    known.append_range(written.explicitArgs);
    auto const specializationScope = callable_identity::signatureScope(specialization);
    Bindings bindings;

    return std::ranges::all_of(std::views::zip(primary.parameters, specialization.parameters), [&](auto const& pair) {
        auto const& [primaryParameter, specializationParameter] = pair;
        auto const pattern = types.parameterTypeRef(
            type_identity::TypeSpelling{primaryParameter.type}, ScopeName{primaryScope}, templateParams, known
        );
        auto const concrete = types.parameterTypeRef(
            type_identity::TypeSpelling{specializationParameter.type}, ScopeName{specializationScope}, {}
        );

        return pattern.has_value() && concrete.has_value() && matchesPattern(*pattern, *concrete, bindings);
    });
}

/**
 * @brief Whether a callable names a specialization of a template: an explicit specialization or instantiation.
 */
template <typename Callable>
bool
isSpecialization(Callable const& callable)
{
    auto const& kind = callable.qualifiers.templateKind;

    return kind == kExplicitSpecialization
        || kind == kExplicitInstantiation
        || kind == kExplicitInstantiationDeclaration;
}

template <typename Callable>
bool
isTemplate(Callable const& callable)
{
    return callable.qualifiers.isTemplate && !isSpecialization(callable);
}

}  // namespace

void
link(Context& context)
{
    auto const types = type_identity::TypeNormalizer(context);
    std::unordered_set<std::string_view> records;
    records.insert_range(context.classes | std::views::transform(&Class::name));
    records.insert_range(context.structs | std::views::transform(&Struct::name));
    records.insert_range(context.unions | std::views::transform(&Union::name));

    // Members of class templates need not be templates themselves, as in `template <> void Box<char>::put(char)`.
    auto const primaryFor =
        [&](auto const& specialization, SpecializedName const& written) -> std::optional<std::string> {
        std::vector<std::string> matches;
        auto const consider = [&](auto const& candidate, bool needsTemplate) {
            if ((needsTemplate && !isTemplate(candidate))
                || isSpecialization(candidate)
                || !isSpecializationOf(specialization, written, candidate, types))
                return;

            auto key = callable_identity::identityKey(candidate);
            if (!std::ranges::contains(matches, key))
                matches.push_back(std::move(key));
        };
        if (records.contains(written.owner)) {
            for (auto const& member : context.memberFunctions) {
                if (member.className == written.owner && member.name == written.name)
                    consider(member, written.classArgs.empty());
            }
        } else {
            auto const qualified = std::format("{}{}{}", written.owner, kScopeDelimiter, written.name);
            for (auto const& function : context.functions) {
                if (function.name == qualified)
                    consider(function, true);
            }
        }

        return matches.size() == 1 ? std::optional(matches.front()) : std::nullopt;
    };

    std::vector<std::pair<std::string*, std::string>> links;
    for (auto& function : context.functions) {
        function.specializationOf.clear();
        if (!isSpecialization(function))
            continue;

        auto const owner = type_identity::enclosingScope(function.name);
        auto const name = std::string_view(function.name).substr(owner.size() + kScopeDelimiter.size());
        if (auto primary = primaryFor(function, specializedName(owner, name, types)))
            links.emplace_back(&function.specializationOf, std::move(*primary));
    }

    for (auto& member : context.memberFunctions) {
        member.specializationOf.clear();
        if (!isSpecialization(member))
            continue;

        if (auto primary = primaryFor(member, specializedName(member.className, member.name, types)))
            links.emplace_back(&member.specializationOf, std::move(*primary));
    }

    for (auto& [field, primary] : links)
        *field = std::move(primary);
}

}  // namespace vibe::specializations
