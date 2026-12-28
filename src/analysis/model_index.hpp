#pragma once

#include "analysis/type_ref.hpp"
#include "core/types.hpp"
#include "util/string_hash.hpp"

#include <cstddef>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace vibe::analysis {

/**
 * @brief A function or member function from the model, reduced to what call resolution needs.
 */
struct Callable {
    /**
     * @brief The unqualified name, such as `get`.
     */
    std::string name;

    /**
     * @brief The qualified record of a member, such as `::ns::Foo`; empty for free functions.
     */
    std::string record;

    /**
     * @brief The scope the return and parameter types are written in, such as `::ns::Foo` or `::ns`.
     */
    std::string scope;

    /**
     * @brief The return type as written.
     */
    std::string returnType;

    /**
     * @brief The parameters' types as written.
     */
    std::vector<std::string> parameterTypes;

    /**
     * @brief The fewest arguments a call can pass: parameters without defaults.
     */
    std::size_t minArgs{};

    /**
     * @brief The most arguments a call can pass; unbounded for variadic functions and parameter packs.
     */
    std::size_t maxArgs{std::numeric_limits<std::size_t>::max()};

    /**
     * @brief The function's own template parameter names.
     */
    std::vector<std::string> templateParams;

    /**
     * @brief Whether the function is a template.
     */
    bool isTemplate{};

    /**
     * @brief Whether the member function is const.
     */
    bool isConst{};

    /**
     * @brief Whether the member function is static.
     */
    bool isStatic{};

    /**
     * @brief Whether the function is declared `[[noreturn]]`.
     */
    bool isNoreturn{};

    /**
     * @brief Whether the member function is a constructor.
     */
    bool isConstructor{};

    /**
     * @brief Where the function is declared and defined.
     */
    std::vector<SourceRange> locations;

    /**
     * @brief The canonical signature key shared by equivalent declarations across files.
     */
    std::string identityKey;

    /**
     * @brief For an explicit specialization or instantiation, the identity key of its template, if found.
     */
    std::string specializationOf;
};

/**
 * @brief A class, struct, or union with its members, bases, and template parameters.
 */
struct RecordInfo {
    /**
     * @brief The qualified name, such as `::ns::Foo`.
     */
    std::string name;

    /**
     * @brief The template parameter names, in order.
     */
    std::vector<std::string> templateParams;

    /**
     * @brief A base class: its spelling with template arguments, and its qualified name when resolved.
     */
    struct Base {
        /**
         * @brief The base as written, such as `Base<T>`.
         */
        std::string type;

        /**
         * @brief The qualified name the model resolved, such as `::ns::Base`, or empty.
         */
        std::string qualified;
    };

    /**
     * @brief The base classes in declaration order.
     */
    std::vector<Base> bases;

    /**
     * @brief Fields by unqualified name.
     */
    std::unordered_map<std::string, Variable const*> fields;

    /**
     * @brief Member functions by unqualified name, every overload.
     */
    std::unordered_map<std::string, std::vector<Callable>> methods;
};

/**
 * @brief Name lookup tables built from a merged context.
 *
 * Names are qualified with a leading `::`, as the context stores them.
 */
class ModelIndex {
public:
    /**
     * @brief Indexes a context. The context must outlive the index.
     *
     * @param context The merged context
     */
    explicit ModelIndex(Context const& context);

    /**
     * @brief The record with a qualified name.
     *
     * @param name The qualified name, such as `::ns::Foo`
     * @return The record, or nothing
     */
    [[nodiscard]] RecordInfo const*
    record(std::string_view name) const;

    /**
     * @brief The alias with a qualified name.
     *
     * @param name The qualified name
     * @return The alias, or nothing
     */
    [[nodiscard]] TypeAlias const*
    alias(std::string_view name) const;

    /**
     * @brief The global or static member variable with a qualified name.
     *
     * @param name The qualified name
     * @return The variable, or nothing
     */
    [[nodiscard]] Variable const*
    global(std::string_view name) const;

    /**
     * @brief The overloads of a free function with a qualified name.
     *
     * @param name The qualified name
     * @return The overloads, or nothing
     */
    [[nodiscard]] std::vector<Callable> const*
    functions(std::string_view name) const;

    /**
     * @brief Whether a qualified name is a namespace that holds declarations.
     *
     * @param name The qualified name
     * @return Whether it is a known namespace
     */
    [[nodiscard]] bool
    isNamespace(std::string_view name) const;

    /**
     * @brief Whether a qualified name is an enumeration.
     *
     * @param name The qualified name
     * @return Whether it is a known enum
     */
    [[nodiscard]] bool
    isEnum(std::string_view name) const;

    /**
     * @brief Whether a qualified name is a record, alias, enumeration, namespace, function, or global variable.
     *
     * @param name The qualified name
     * @return Whether anything has that name
     */
    [[nodiscard]] bool
    isDeclared(std::string_view name) const;

    /**
     * @brief The qualified names of the records with an unqualified name.
     *
     * @param name The unqualified name
     * @return The qualified names, possibly empty
     */
    [[nodiscard]] std::vector<std::string> const&
    recordsNamed(std::string_view name) const;

    /**
     * @brief The qualified names of the aliases with an unqualified name.
     *
     * @param name The unqualified name
     * @return The qualified names, possibly empty
     */
    [[nodiscard]] std::vector<std::string> const&
    aliasesNamed(std::string_view name) const;

    /**
     * @brief The qualified names of the free functions with an unqualified name.
     *
     * @param name The unqualified name
     * @return The qualified names, possibly empty
     */
    [[nodiscard]] std::vector<std::string> const&
    functionsNamed(std::string_view name) const;

    /**
     * @brief Every field with an unqualified name, in any record.
     *
     * @param name The unqualified name
     * @return The fields, possibly empty
     */
    [[nodiscard]] std::vector<Variable const*> const&
    fieldsNamed(std::string_view name) const;

    /**
     * @brief Every global variable with an unqualified name, in any namespace.
     *
     * @param name The unqualified name
     * @return The variables, possibly empty
     */
    [[nodiscard]] std::vector<Variable const*> const&
    globalsNamed(std::string_view name) const;

    /**
     * @brief Every member function with an unqualified name, in any record.
     *
     * @param name The unqualified name
     * @return The overloads, possibly empty
     */
    [[nodiscard]] std::vector<Callable const*> const&
    methodsNamed(std::string_view name) const;

    /**
     * @brief Whether any function or member function with this unqualified name is `[[noreturn]]`.
     *
     * @param name The unqualified name
     * @return Whether calls to it never return
     */
    [[nodiscard]] bool
    isNoreturn(std::string_view name) const;

private:
    template <typename Value>
    using StringMap = std::unordered_map<std::string, Value, util::StringHash, std::equal_to<>>;
    using StringSet = std::unordered_set<std::string, util::StringHash, std::equal_to<>>;

    StringMap<RecordInfo> records_;
    StringMap<TypeAlias const*> aliases_;
    StringMap<Variable const*> globals_;
    StringMap<std::vector<Callable>> functions_;
    StringSet namespaces_;
    StringSet enums_;
    StringMap<std::vector<std::string>> recordsByName_;
    StringMap<std::vector<std::string>> aliasesByName_;
    StringMap<std::vector<std::string>> functionsByName_;
    StringMap<std::vector<Variable const*>> fieldsByName_;
    StringMap<std::vector<Variable const*>> globalsByName_;
    StringMap<std::vector<Callable const*>> methodsByName_;
    StringSet noreturn_;
};

/**
 * @brief The part of a qualified name before its last `::`, such as `::ns` for `::ns::Foo`.
 *
 * @param name The qualified name
 * @return The enclosing scope, empty for a name at global scope
 */
std::string
parentScope(std::string_view name);

/**
 * @brief The last component of a qualified name, without template arguments.
 *
 * @param name The name
 * @return The unqualified name
 */
std::string
lastComponent(std::string_view name);

/**
 * @brief What a standard or user-registered template does under dereference, member access, and calls.
 *
 * Results are type spellings in which `$1`, `$2`, ... stand for the template's arguments.
 */
struct TypeRule {
    /**
     * @brief The template's qualified name, such as `std::optional`.
     */
    std::string name;

    /**
     * @brief The type of `*x`.
     */
    std::string deref;

    /**
     * @brief The type `x->` reaches.
     */
    std::string arrow;

    /**
     * @brief The type of `x[i]`.
     */
    std::string subscript;

    /**
     * @brief The element a range-for loop over `x` visits.
     */
    std::string element;

    /**
     * @brief Member function return types by name.
     */
    std::unordered_map<std::string, std::string> methods;

    /**
     * @brief Field types by name.
     */
    std::unordered_map<std::string, std::string> fields;

    /**
     * @brief Nested types by name, such as `iterator`.
     */
    std::unordered_map<std::string, std::string> nested;

    /**
     * @brief Whether `std::get<N>(x)` gives the N-th template argument.
     */
    bool indexedGet{};

    /**
     * @brief Whether two rules describe the same template the same way.
     */
    bool
    operator==(TypeRule const&) const = default;
};

/**
 * @brief The rules Vibe knows for standard templates: optional, expected, smart pointers, containers.
 *
 * @return The rules by template name
 */
std::unordered_map<std::string, TypeRule>
defaultTypeRules();

/**
 * @brief Whether a rule describes a type, whether or not the name starts with `::`.
 *
 * @param rules The rules by name
 * @param name The qualified type name, such as `std::vector` or `::std::vector`
 * @return Whether there is a rule for the type
 */
bool
hasTypeRule(std::unordered_map<std::string, TypeRule> const& rules, std::string_view name);

}  // namespace vibe::analysis
