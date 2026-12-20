#pragma once

#include "core/types.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ts {

class Node;

}  // namespace ts

namespace vibe::detail {

SourceRange
sourceRange(ts::Node const& node);

SourceRange
declarationRange(ts::Node const& node);

/**
 * @brief Whether the specifier is directly followed by `;`, as in `union U;` or `enum E;`.
 */
bool
isFollowedBySemicolon(ts::Node const& specifier);

/**
 * @brief The spelling of the child stored under @p field, or an empty string.
 */
std::string
fieldText(ts::Node const& node, std::string_view field, std::string_view source);

/**
 * @brief Whether a declaration defines the record it declares objects of, as in `struct T {} t;`.
 *
 * Such a declaration carries two entities: the comment before it documents the record and a
 * trailing comment documents the objects, as Doxygen reads it.
 */
bool
isRecordDefinitionWithObjects(ts::Node const& declaration);

/**
 * @brief The `friend` declaration a function declaration in a record body belongs to, if any.
 *
 * tree-sitter-cpp reads `constexpr friend auto f();` as a placeholder type constrained by a
 * concept named `friend`; such a declaration is its own friend declaration.
 */
std::optional<ts::Node>
friendDeclarationOf(ts::Node const& declaration, std::string_view source);

/**
 * @brief Whether tree-sitter-cpp read `friend` as the constraint of the declaration's `auto` type.
 */
bool
isFriendPlaceholder(ts::Node const& declaration, std::string_view source);

/**
 * @brief Reads names, types, and template and function parameters from declaration syntax.
 */
class ParserHelper {
public:
    static std::optional<ts::Node>
    declaratorName(ts::Node const& declarator);

    /**
     * @brief The declarator spelling without @p name and trailing whitespace, e.g. `*[4]` for `*name[4]`.
     */
    static std::string
    declaratorSuffix(ts::Node const& declarator, std::optional<ts::Node> const& name, std::string_view source);

    static std::string
    declaredType(
        ts::Node const& declaration,
        ts::Node const& declarator,
        ts::Node const& name,
        std::string_view source
    );

    static bool
    isLocalDeclaration(ts::Node const& declaration);

    static std::vector<TemplateParameter>
    extractTemplateParameters(ts::Node const& node, std::string_view source);

    static std::vector<Parameter>
    extractParameters(ts::Node const& paramList, std::string_view source);

    static std::vector<TemplateParameter>
    findTemplateParameters(ts::Node const& node, std::string_view source);

    /**
     * @brief The template headers written directly before a declaration, outermost first.
     *
     * An out-of-class member of a class template repeats the class's headers before its own, as in
     * `template <class T> template <class U> void Box<T>::emplace(U)`. An explicit specialization
     * header `template <>` contributes an empty list.
     */
    static std::vector<std::vector<TemplateParameter>>
    templateHeaders(ts::Node const& node, std::string_view source);

    /**
     * @brief The template kind of an explicit instantiation.
     *
     * @param instantiation A `template_instantiation` node
     * @return `explicit-instantiation-declaration` for `extern template`, otherwise `explicit-instantiation`
     */
    static std::string
    instantiationKind(ts::Node const& instantiation);
};

}  // namespace vibe::detail
