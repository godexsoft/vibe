#pragma once

#include "analysis/type_ref.hpp"
#include "core/string_view_type.hpp"
#include "core/types.hpp"
#include "util/string_hash.hpp"

#include <strong_type/implicitly_convertible_to.hpp>

#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

/**
 * @brief Canonical type spellings, so that declarations written with equivalent types share one identity.
 */
namespace vibe::type_identity {

/**
 * @brief A type as written in source, such as `std::vector<T> const&`.
 */
using TypeSpelling = core::StringViewType<struct type_spelling_t, strong::implicitly_convertible_to<std::string_view>>;

/**
 * @brief The `::`-separated components of a qualified name, ignoring separators inside template arguments.
 *
 * @param name A name such as `::api::Box<std::string>::Inner`
 * @return The components, such as `api`, `Box<std::string>`, and `Inner`
 */
std::vector<std::string_view>
splitQualified(std::string_view name);

/**
 * @brief The position of the last `::` outside template arguments.
 *
 * @param name A name such as `::api::Box<std::string>::put`
 * @return The position, or `std::string_view::npos` for an unqualified name
 */
std::size_t
lastScopeSeparator(std::string_view name);

/**
 * @brief The scope that encloses a qualified name, ignoring `::` inside template arguments.
 *
 * @param name A name such as `::api::Box<std::string>::put`
 * @return The scope, such as `::api::Box<std::string>`; empty for a global or unqualified name
 */
std::string_view
enclosingScope(std::string_view name);

/**
 * @brief A scope and every scope around it, in the order C++ searches them.
 *
 * @param scope A qualified scope, such as `::api::Box`
 * @return The scopes, such as `::api::Box`, `::api`, and the empty global scope
 */
std::vector<std::string_view>
enclosingScopes(std::string_view scope);

/**
 * @brief The last component of a qualified name, without template arguments.
 *
 * @param name A name such as `::api::Box<T*>`
 * @return The base name, such as `Box`
 */
std::string_view
baseName(std::string_view name);

/**
 * @brief Rewrites type spellings into a canonical form using the aliases and types of scanned sources.
 *
 * The canonical form expands type aliases and alias templates through any number of layers,
 * qualifies scanned records, enumerations, and concepts with their full names, follows namespace
 * aliases, using-declarations, and using-directives, and replaces template parameter names with
 * their positions.
 * A name that does not resolve to a scanned declaration, such as `std::optional`, keeps its
 * spelling. When declarations disagree about what a name means, the name is left as written.
 */
class TypeNormalizer {
public:
    /**
     * @brief Indexes the declarations of several contexts, such as the inputs of a merge.
     *
     * @param contexts The contexts; they must outlive the normalizer.
     */
    explicit TypeNormalizer(std::span<Context const> contexts);

    /**
     * @brief Indexes the declarations of one context.
     *
     * @param context The context; it must outlive the normalizer.
     */
    explicit TypeNormalizer(Context const& context);

    /**
     * @brief The canonical spelling of a type.
     *
     * @param type The type as written
     * @param scope The qualified scope in which the type is written, such as `::api::Reader`
     * @param templateParams The template parameters in scope; their names become `$1`, `$2`, ...
     * @return The canonical spelling, or the trimmed input when it cannot be parsed
     */
    [[nodiscard]] std::string
    type(TypeSpelling type, ScopeName scope, std::vector<TemplateParameter> const& templateParams) const;

    /**
     * @brief The canonical spelling of a parameter type, which ignores top-level cv-qualifiers.
     *
     * `void f(int const)` and `void f(int)` declare the same function.
     *
     * @param type The type as written
     * @param scope The qualified scope in which the type is written
     * @param templateParams The template parameters in scope
     * @return The canonical spelling
     */
    [[nodiscard]] std::string
    parameterType(TypeSpelling type, ScopeName scope, std::vector<TemplateParameter> const& templateParams) const;

    /**
     * @brief The canonical structure of a parameter type, for comparing types part by part.
     *
     * @param type The type as written
     * @param scope The qualified scope in which the type is written
     * @param templateParams The template parameters in scope; they become placeholders `$1`, `$2`, ...
     * @param arguments Canonical types for the leading template parameters, which replace their placeholders
     * @return The canonical type without top-level cv-qualifiers, or nothing when it cannot be parsed
     */
    [[nodiscard]] std::optional<analysis::TypeRef>
    parameterTypeRef(
        TypeSpelling type,
        ScopeName scope,
        std::vector<TemplateParameter> const& templateParams,
        std::span<analysis::TypeRef const> arguments = {}
    ) const;

    /**
     * @brief The canonical structure of a type, for comparing types part by part.
     *
     * @param type The type as written
     * @param scope The qualified scope in which the type is written
     * @param templateParams The template parameters in scope; they become placeholders `$1`, `$2`, ...
     * @param arguments Canonical types for the leading template parameters, which replace their placeholders
     * @return The canonical type, or nothing when it cannot be parsed
     */
    [[nodiscard]] std::optional<analysis::TypeRef>
    typeRef(
        TypeSpelling type,
        ScopeName scope,
        std::vector<TemplateParameter> const& templateParams,
        std::span<analysis::TypeRef const> arguments = {}
    ) const;

    /**
     * @brief An expression with template parameter names replaced by their positions.
     *
     * @param expression The expression as written, such as a `requires` clause
     * @param templateParams The template parameters in scope
     * @return The rewritten expression
     */
    [[nodiscard]] static std::string
    expression(std::string_view expression, std::vector<TemplateParameter> const& templateParams);

    /**
     * @brief The template parameters of a scanned record and the records that enclose it, outermost first.
     *
     * @param record The qualified record name, such as `::api::Box::Inner` or `::api::Box<T*>`
     * @return The parameters, empty when no enclosing record is a template
     */
    [[nodiscard]] std::vector<TemplateParameter>
    recordTemplateParams(std::string_view record) const;

    /**
     * @brief The canonical owner key of a scanned record, as an out-of-class definition would name it.
     *
     * A primary class template `::api::Box` has the key `::api::Box<$1>`, a partial specialization
     * `::api::Box<T*>` has `::api::Box<$1*>`, and a non-template record its qualified name.
     *
     * @param record The qualified record name
     * @return The key
     */
    [[nodiscard]] std::string
    recordKey(std::string_view record) const;

    /**
     * @brief The canonical owner key of an owner written on an out-of-class definition.
     *
     * @param owner The qualified owner as written, such as `::api::Box<U>`
     * @param ownerTemplateParams The class template headers repeated on the definition
     * @return The key, comparable with recordKey()
     */
    [[nodiscard]] std::string
    ownerKey(std::string_view owner, std::vector<TemplateParameter> const& ownerTemplateParams) const;

private:
    struct Impl;

    /**
     * @brief A using-directive whose target is a scanned namespace or namespace alias.
     */
    struct Directive {
        /**
         * @brief The scope that contains the directive.
         */
        std::string_view scope;

        /**
         * @brief The qualified name of the namespace it nominates.
         */
        std::string nominated;
    };

    using AliasIndex =
        std::unordered_map<std::string, std::vector<TypeAlias const*>, util::StringHash, std::equal_to<>>;
    using BindingIndex =
        std::unordered_map<std::string, std::vector<Context::ScopeBinding const*>, util::StringHash, std::equal_to<>>;
    using NameSet = std::unordered_set<std::string, util::StringHash, std::equal_to<>>;
    using RecordParams =
        std::unordered_map<std::string, std::vector<TemplateParameter> const*, util::StringHash, std::equal_to<>>;

    /**
     * @brief Indexes the declarations and bindings of a context.
     *
     * @param context The context to index; it must outlive this object
     */
    void
    add(Context const& context);

    /**
     * @brief Prepares what depends on all contexts, after the last one was added.
     */
    void
    finishIndex();

    AliasIndex aliases_;
    BindingIndex namespaceAliases_;
    BindingIndex usingDeclarations_;
    std::vector<Context::ScopeBinding const*> inlineNamespaces_;
    std::vector<Context::ScopeBinding const*> directives_;
    std::vector<Directive> nominations_;
    NameSet indexedNamespaces_;
    NameSet lastComponents_;
    NameSet types_;
    NameSet namespaces_;
    NameSet specialized_;
    RecordParams recordParams_;
};

}  // namespace vibe::type_identity
