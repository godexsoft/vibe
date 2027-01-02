#pragma once

#include "context/type_identity.hpp"
#include "core/constants.hpp"
#include "core/types.hpp"

#include <algorithm>
#include <concepts>
#include <format>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

/**
 * @brief Source-based identity of functions, used to match declarations, definitions, and selectors.
 */
namespace vibe::callable_identity {

/**
 * @brief Spelling of a variadic parameter or pack expansion in rendered signatures.
 */
constexpr auto kEllipsis = "...";

/**
 * @brief Compares template parameter lists by kind, type, and packs, ignoring names and defaults.
 *
 * @param lhs The first parameter list
 * @param rhs The second parameter list
 * @return Whether the lists declare the same template shape
 */
[[nodiscard]] inline bool
hasSameTemplateShape(std::vector<TemplateParameter> const& lhs, std::vector<TemplateParameter> const& rhs)
{
    return lhs.size() == rhs.size() && std::ranges::all_of(std::views::zip(lhs, rhs), [](auto const& pair) {
               auto const& [left, right] = pair;

               return left.kind == right.kind
                   && left.type == right.type
                   && left.isPack == right.isPack
                   && hasSameTemplateShape(left.templateParams, right.templateParams);
           });
}

/**
 * @brief Spells the parts of a signature exactly as written.
 */
struct SourceSpelling {
    /**
     * @brief The type as written.
     *
     * @param type The written type
     * @return The same text
     */
    [[nodiscard]] static std::string
    type(std::string const& type)
    {
        return type;
    }

    /**
     * @brief The parameter type as written.
     *
     * @param type The written type
     * @return The same text
     */
    [[nodiscard]] static std::string
    parameterType(std::string const& type)
    {
        return type;
    }

    /**
     * @brief The expression as written.
     *
     * @param expression The written expression
     * @return The same text
     */
    [[nodiscard]] static std::string
    expression(std::string const& expression)
    {
        return expression;
    }
};

/**
 * @brief Spells the parts of a signature canonically, as seen from the callable's scope.
 */
struct CanonicalSpelling {
    /**
     * @brief The normalizer that knows the scanned aliases and types.
     */
    type_identity::TypeNormalizer const& normalizer;

    /**
     * @brief The scope in which the signature is written.
     */
    ScopeName scope;

    /**
     * @brief The callable's template parameters, which are renamed by position.
     */
    std::vector<TemplateParameter> const& templateParams;

    /**
     * @brief The canonical type.
     *
     * @param type The written type
     * @return The canonical spelling
     */
    [[nodiscard]] std::string
    type(std::string const& type) const
    {
        return normalizer.type(type_identity::TypeSpelling{type}, scope, templateParams);
    }

    /**
     * @brief The canonical parameter type, without top-level cv-qualifiers.
     *
     * @param type The written type
     * @return The canonical spelling
     */
    [[nodiscard]] std::string
    parameterType(std::string const& type) const
    {
        return normalizer.parameterType(type_identity::TypeSpelling{type}, scope, templateParams);
    }

    /**
     * @brief The expression with template parameters renamed by position.
     *
     * @param expression The written expression
     * @return The rewritten expression
     */
    [[nodiscard]] std::string
    expression(std::string const& expression) const
    {
        return type_identity::TypeNormalizer::expression(expression, templateParams);
    }
};

/**
 * @brief Appends an encoding of a template parameter list's shape, ignoring names and defaults.
 *
 * @param signature The key to extend
 * @param parameters The template parameters to encode
 * @param spelling How to spell the types of non-type parameters
 */
inline void
appendTemplateShape(std::string& signature, std::vector<TemplateParameter> const& parameters, auto const& spelling)
{
    static constexpr auto kTemplate = "template";

    signature += '<';
    for (auto const& parameter : parameters) {
        auto const type = parameter.type.empty() ? parameter.type : spelling.type(parameter.type);
        signature += parameter.kind + ':';
        signature += std::format("{}:{}", type.size(), type);
        if (parameter.isPack)
            signature += kEllipsis;

        if (parameter.kind == kTemplate)
            appendTemplateShape(signature, parameter.templateParams, SourceSpelling{});

        signature += ';';
    }

    signature += '>';
}

/**
 * @brief Builds a key that identifies a callable by the spelling of its signature.
 *
 * Overloads that differ in parameters, qualifiers, template shape, or constraints get different keys.
 *
 * @tparam Callable Function or MemberFunction
 * @tparam Spelling SourceSpelling or CanonicalSpelling
 * @param callable The callable to identify
 * @param includeOwner Whether a member function's key includes its owning record
 * @param spelling How to spell types and expressions, as written by default
 * @return The identity key
 */
template <typename Callable, typename Spelling = SourceSpelling>
[[nodiscard]] std::string
signatureKey(Callable const& callable, bool includeOwner = true, Spelling const& spelling = {})
{
    static constexpr auto kDestructorMarker = "~";
    static constexpr auto kDeductionGuide = " deduction guide";
    static constexpr auto kConst = " const";
    static constexpr auto kVolatile = " volatile";
    static constexpr auto kExplicitKindPrefix = "explicit-";
    static constexpr auto kReturnMarker = " -> ";

    std::string signature;
    if constexpr (std::same_as<Callable, MemberFunction>) {
        if (includeOwner)
            signature = callable.className + std::string(constants::kNamespaceDelimiter);

        signature += !includeOwner && callable.isDestructor ? kDestructorMarker : callable.name;
    } else {
        signature = callable.name;
    }

    if (callable.qualifiers.isTemplate)
        appendTemplateShape(signature, callable.templateParams, spelling);

    if (callable.qualifiers.isDeductionGuide)
        signature += kDeductionGuide;

    signature += '(';
    for (auto const& parameter : callable.parameters) {
        auto const type = spelling.parameterType(parameter.type);
        signature += std::format("{}, {}", type.size(), type);
    }

    if (callable.qualifiers.isVariadic)
        signature += kEllipsis;

    signature += ')';
    if (callable.isConst)
        signature += kConst;

    if (callable.qualifiers.isVolatile)
        signature += kVolatile;

    signature += callable.qualifiers.refQualifier;
    for (auto const& clause : callable.qualifiers.requiresClauses) {
        auto const expression = spelling.expression(clause);
        signature += std::format("{}, {}", expression.size(), expression);
    }

    // A function template's signature includes its return type, which also tells explicit specializations such
    // as `template <> std::optional<A> parse(std::string const&)` and `... std::optional<B> parse(...)` apart.
    auto const ownsTemplate = callable.qualifiers.isTemplate && !callable.templateParams.empty();
    if (ownsTemplate || callable.qualifiers.templateKind.starts_with(kExplicitKindPrefix)) {
        auto const type = spelling.type(callable.returnType);
        signature += std::format("{}{}, {}", kReturnMarker, type.size(), type);
    }

    return signature;
}

/**
 * @brief The qualified scope in which a callable's signature is written.
 *
 * A friend declared inside a record is written in that record, so its member types resolve there first.
 *
 * @tparam Callable Function or MemberFunction
 * @param callable The callable
 * @return The owning record or namespace, such as `::api::Reader`
 */
template <typename Callable>
[[nodiscard]] std::string_view
signatureScope(Callable const& callable)
{
    if constexpr (std::same_as<Callable, MemberFunction>) {
        return callable.className;
    } else {
        return callable.declaringRecord.empty()
            ? type_identity::enclosingScope(callable.name)
            : std::string_view(callable.declaringRecord);
    }
}

/**
 * @brief Builds the key shared by declarations with equivalent signatures.
 *
 * Unlike signatureKey(), types are compared after expanding aliases, qualifying scanned names,
 * and renaming template parameters, so `f(Opt<int>)` and `f(std::optional<int>)` share a key when
 * `Opt` is an alias template for `std::optional`.
 *
 * @tparam Callable Function or MemberFunction
 * @param callable The callable to identify
 * @param normalizer The aliases and types of the scanned sources
 * @param includeOwner Whether a member function's key includes its owning record
 * @return The identity key
 */
template <typename Callable>
[[nodiscard]] std::string
canonicalKey(Callable const& callable, type_identity::TypeNormalizer const& normalizer, bool includeOwner = true)
{
    // Parameters of enclosing class templates come first, so `Box::put(T)` declared in the class and
    // `template <class U> void Box<U>::put(U)` defined outside it both spell the parameter `$1`.
    auto templateParams = callable.ownerTemplateParams.empty()
        ? normalizer.recordTemplateParams(signatureScope(callable))
        : callable.ownerTemplateParams;
    templateParams.append_range(callable.templateParams);
    auto const spelling = CanonicalSpelling{
        .normalizer = normalizer,
        .scope = ScopeName{signatureScope(callable)},
        .templateParams = templateParams,
    };

    return signatureKey(callable, includeOwner, spelling);
}

/**
 * @brief The identity key recorded for a callable, or its source-spelled key when none was recorded.
 *
 * @tparam Callable Function or MemberFunction
 * @param callable The callable
 * @return The identity key
 */
template <typename Callable>
[[nodiscard]] std::string
identityKey(Callable const& callable)
{
    return callable.identityKey.empty() ? signatureKey(callable) : callable.identityKey;
}

/**
 * @brief Whether a function is really a call of a macro with a body, such as `TEST(Suite, Name) { ... }`.
 *
 * Only constructors, destructors, conversions, and deduction guides have no return type, and except for the last, they
 * have an owner.
 *
 * @param function The function
 * @return Whether nothing can call it by its name
 */
[[nodiscard]] inline bool
isMacroCall(Function const& function)
{
    return function.returnType.empty()
        && function.qualifiedOwner.empty()
        && function.declaringRecord.empty()
        && !function.qualifiers.isConversion
        && !function.qualifiers.isDeductionGuide;
}

/**
 * @brief Records the canonical identity key of every callable in a context.
 *
 * @param context The context to update
 */
inline void
assignIdentityKeys(Context& context)
{
    auto const normalizer = type_identity::TypeNormalizer(context);
    for (auto& function : context.functions)
        function.identityKey = canonicalKey(function, normalizer);

    for (auto& member : context.memberFunctions)
        member.identityKey = canonicalKey(member, normalizer);
}

}  // namespace vibe::callable_identity
