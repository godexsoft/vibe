#pragma once

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

/**
 * @brief Structured types and the queries spells make about types, declarations, and control flow.
 */
namespace vibe::analysis {

/**
 * @brief A C++ type parsed from its spelling: qualified name, template arguments, and declarator parts.
 *
 * A type that is not a plain qualified name, such as a function type or `decltype(...)`, keeps its
 * spelling in `opaque` and has no components. A non-type template argument is a TypeRef with
 * `isValue` set and its expression text in `opaque`.
 */
struct TypeRef {
    /**
     * @brief One `::`-separated part of a qualified name, with its template arguments.
     */
    struct Component {
        /**
         * @brief The identifier.
         */
        std::string name;

        /**
         * @brief Template arguments, when `hasArgs` is set.
         */
        std::vector<TypeRef> args;

        /**
         * @brief Whether the component was written with a template argument list, possibly empty.
         */
        bool hasArgs{};
    };

    /**
     * @brief The reference qualifier.
     */
    enum class Reference {
        /**
         * @brief Not a reference.
         */
        None,
        /**
         * @brief An lvalue reference, `&`.
         */
        LValue,
        /**
         * @brief An rvalue or forwarding reference, `&&`.
         */
        RValue,
    };

    /**
     * @brief The parts of the qualified name; empty for opaque types and values.
     */
    std::vector<Component> components;

    /**
     * @brief Whether the name was written with a leading `::`.
     */
    bool global{};

    /**
     * @brief Whether the named type itself is const, as in `T const*` or `T const`.
     */
    bool baseConst{};

    /**
     * @brief Whether the named type itself is volatile.
     */
    bool baseVolatile{};

    /**
     * @brief One entry per pointer level, innermost first; each tells whether that pointer is const.
     */
    std::vector<bool> pointers;

    /**
     * @brief The reference qualifier.
     */
    Reference reference{Reference::None};

    /**
     * @brief Whether the type ends with a pack expansion `...`.
     */
    bool pack{};

    /**
     * @brief Whether this is a non-type template argument.
     */
    bool isValue{};

    /**
     * @brief The spelling of a type or value that has no qualified name.
     */
    std::string opaque;

    /**
     * @brief The type as written, when this one was reached by expanding an alias.
     */
    std::shared_ptr<TypeRef const> alias;

    /**
     * @brief Whether the type came from a project-wide name match rather than from the receiver's type.
     */
    bool byName{};

    /**
     * @brief The qualified name without template arguments, such as `std::optional`; empty when opaque.
     *
     * @return The head
     */
    [[nodiscard]] std::string
    head() const;

    /**
     * @brief The last component's name, such as `optional` for `std::optional<int>`.
     *
     * @return The short name, or an empty string when opaque
     */
    [[nodiscard]] std::string
    shortName() const;

    /**
     * @brief The template arguments of the last component.
     *
     * @return The arguments, empty when there are none
     */
    [[nodiscard]] std::vector<TypeRef> const&
    args() const;

    /**
     * @brief Whether the type is `auto` or `decltype(auto)`, possibly with qualifiers.
     *
     * @return Whether it is a placeholder
     */
    [[nodiscard]] bool
    isAuto() const;

    /**
     * @brief Whether the outermost level is const: the last pointer, or the named type when there is none.
     *
     * @return Whether the type is const
     */
    [[nodiscard]] bool
    isConst() const;

    /**
     * @brief The normalized spelling, such as `std::optional<int> const&`.
     *
     * @return The text
     */
    [[nodiscard]] std::string
    text() const;

    /**
     * @brief The same type without its reference and top-level cv qualifiers.
     *
     * @return The decayed type
     */
    [[nodiscard]] TypeRef
    decayed() const;

    /**
     * @brief Whether two types are spelled the same after normalization, ignoring alias links.
     *
     * @param other The type to compare with
     * @return Whether the spellings match
     */
    [[nodiscard]] bool
    isSameAs(TypeRef const& other) const;
};

/**
 * @brief Parses a type from its spelling.
 *
 * @param text The type, such as `std::map<int, std::vector<Foo>> const&`
 * @return The type, or nothing when the text is empty or not a type
 */
std::optional<TypeRef>
parseType(std::string_view text);

/**
 * @brief Replaces template parameter names and `$N` placeholders in a type.
 *
 * A placeholder `$1` stands for the first argument. Qualifiers on the placeholder combine with the
 * argument's own qualifiers.
 *
 * @param type The type to rewrite
 * @param bindings Parameter names, or `$1`, `$2`, ..., with the types they stand for
 * @return The rewritten type
 */
TypeRef
substitute(TypeRef const& type, std::unordered_map<std::string, TypeRef> const& bindings);

/**
 * @brief The type an expression of type @p type has after dereferencing a pointer level.
 *
 * @param type A pointer type
 * @return The pointee, or nothing when the type is not a pointer
 */
std::optional<TypeRef>
removePointer(TypeRef const& type);

}  // namespace vibe::analysis
