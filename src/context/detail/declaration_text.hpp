#pragma once

#include "core/fields.hpp"
#include "core/types.hpp"
#include "util/type_traits.hpp"

#include <algorithm>
#include <concepts>
#include <format>
#include <iterator>
#include <ranges>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace vibe::detail {

/**
 * @brief The keyword that starts the name of an operator.
 */
inline constexpr std::string_view kOperator = "operator";

/**
 * @brief Whether a character can be part of an identifier; all bytes of a non-ASCII character can.
 *
 * @param character The character
 * @return Whether it can
 */
[[nodiscard]] constexpr bool
isWordCharacter(char character)
{
    static constexpr auto kFirstNonAscii = 0x80;

    return (character >= 'a' && character <= 'z')
        || (character >= 'A' && character <= 'Z')
        || (character >= '0' && character <= '9')
        || character == '_'
        || static_cast<unsigned char>(character) >= kFirstNonAscii;
}

/**
 * @brief The identifiers and keywords in a text, including those in comments and string literals.
 *
 * @param text The text, which must outlive the result
 * @return A view of the words in order, with repetitions
 */
[[nodiscard]] inline auto
wordsIn(std::string_view text)
{
    auto const isSameKind = [](char left, char right) { return isWordCharacter(left) == isWordCharacter(right); };
    auto const isWord = [](std::string_view part) {
        return isWordCharacter(part.front()) && (part.front() < '0' || part.front() > '9');
    };

    return text
        | std::views::chunk_by(isSameKind)
        | std::views::transform([](auto part) { return std::string_view(part); })
        | std::views::filter(isWord);
}

/**
 * @brief The word by which code refers to a declaration: its name without scopes and template arguments.
 *
 * A destructor shares the name of its class. The name of an operator consists of `operator` and its symbol or type.
 *
 * @param name The name of the declaration, such as `::ns::Box<int>::size`
 * @return The word, such as `size` or `operator==`; empty for a declaration without a name
 */
[[nodiscard]] std::string
lookupName(std::string_view name);

/**
 * @brief What follows each `operator` keyword in a text, without the space between them.
 *
 * @param text The text, which must outlive the result
 * @return The rest of the text after each keyword, such as `==(other)`
 */
[[nodiscard]] std::vector<std::string_view>
operatorsIn(std::string_view text);

/**
 * @brief Everything about a declaration that can matter to code in other files, in a form for comparing and searching.
 *
 * Leaves out locations, documentation, what a function calls, and which records derive from a record.
 *
 * @tparam T A declaration of the model or a field of one
 * @param value The declaration
 * @param text Receives the text
 */
template <class T>
void
appendDeclarationText(T const& value, std::string& text)
{
    static constexpr auto kSeparator = '\n';
    static constexpr auto kEnd = '\f';

    if constexpr (std::same_as<T, SourceRange> || std::same_as<T, Document> || std::same_as<T, CallReference>) {
        return;
    } else if constexpr (std::same_as<T, std::string>) {
        text += value;
        text += kSeparator;
    } else if constexpr (std::is_arithmetic_v<T>) {
        std::format_to(std::back_inserter(text), "{:d}\n", value);
    } else if constexpr (util::IsOptional<T>::value) {
        if (value.has_value())
            appendDeclarationText(*value, text);
    } else if constexpr (util::IsVector<T>::value) {
        std::ranges::for_each(value, [&](auto const& item) { appendDeclarationText(item, text); });
        text += kEnd;
    } else if constexpr (std::same_as<T, RecordDetails>) {
        appendDeclarationText(value.enclosingRecord, text);
        appendDeclarationText(value.templateKind, text);
        appendDeclarationText(value.requiresClauses, text);
        appendDeclarationText(value.access, text);
        appendDeclarationText(value.bases, text);
        appendDeclarationText(value.friends, text);
        appendDeclarationText(value.isAbstract, text);
    } else {
        core::visitFields(value, [&](auto const&... fields) { (appendDeclarationText(fields, text), ...); });
    }
}

/**
 * @brief The text that `appendDeclarationText` makes of one declaration.
 *
 * @tparam T The type of the declaration
 * @param declaration The declaration
 * @return The text
 */
template <class T>
[[nodiscard]] std::string
declarationText(T const& declaration)
{
    std::string text;
    appendDeclarationText(declaration, text);

    return text;
}

/**
 * @brief The types of template parameters, where a lookup goes on, without their names.
 *
 * @param parameters The template parameters
 * @return The types and defaults, separated by line breaks
 */
[[nodiscard]] std::string
typesOf(std::vector<TemplateParameter> const& parameters);

/**
 * @brief The types of parameters, without their names and default arguments.
 *
 * @param parameters The parameters
 * @return The types, separated by line breaks
 */
[[nodiscard]] std::string
typesOf(std::vector<Parameter> const& parameters);

/**
 * @brief The types of the bases of a record.
 *
 * @param record The record
 * @return The types as written and with their full names, separated by line breaks
 */
[[nodiscard]] std::string
basesOf(RecordDetails const& record);

/**
 * @brief The parts of a declaration that a lookup continues with, such as the return type of a function.
 *
 * Names of parameters, for example, lead nowhere.
 *
 * @tparam T The type of the declaration
 * @param declaration The declaration
 * @return The parts, separated by line breaks
 */
template <class T>
[[nodiscard]] std::string
referencesOf(T const& declaration)
{
    static constexpr auto kLineBreak = '\n';

    std::string text;
    if constexpr (std::same_as<T, Context::ScopeBinding>) {
        text = declaration.target;
    } else if constexpr (std::same_as<T, Concept>) {
        text = declaration.constraint;
    } else if constexpr (std::same_as<T, Enum>) {
        text = declaration.underlyingType;
    } else if constexpr (std::same_as<T, TypeAlias>) {
        text = declaration.targetType;
    } else if constexpr (std::same_as<T, Variable>) {
        text = declaration.type;
    } else if constexpr (std::same_as<T, Macro>) {
        text = declaration.replacement;
    } else if constexpr (requires { declaration.record; }) {
        text = basesOf(declaration.record);
    } else if constexpr (requires { declaration.returnType; }) {
        appendDeclarationText(declaration.returnType, text);
        appendDeclarationText(declaration.specializationOf, text);
        text += typesOf(declaration.parameters);
        text += typesOf(declaration.ownerTemplateParams);
    }

    if constexpr (requires { declaration.templateParams; }) {
        text += kLineBreak;
        text += typesOf(declaration.templateParams);
    }

    return text;
}

/**
 * @brief The record a declaration is a member of, whose bases and template parameters its types can depend on.
 *
 * @tparam T The type of the declaration
 * @param declaration The declaration
 * @return The full name; empty for a declaration that is not a member
 */
template <class T>
[[nodiscard]] std::string_view
ownerOf(T const& declaration)
{
    if constexpr (requires { declaration.className; }) {
        return declaration.className;
    } else if constexpr (requires { declaration.record; }) {
        return declaration.record.enclosingRecord;
    } else if constexpr (requires { declaration.declaringRecord; }) {
        return declaration.declaringRecord.empty() ? declaration.qualifiedOwner : declaration.declaringRecord;
    } else {
        static constexpr auto kScopeSeparator = "::";

        // The scope of an alias is a part of its name.
        auto const name = std::string_view(declaration.name);

        return name.substr(0, std::min(name.rfind(kScopeSeparator), name.size()));
    }
}

}  // namespace vibe::detail
