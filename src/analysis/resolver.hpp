#pragma once

#include "analysis/model_index.hpp"
#include "analysis/node_key.hpp"
#include "analysis/type_ref.hpp"
#include "context/scope_lookup.hpp"
#include "context/type_identity.hpp"
#include "util/treesitter_node.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace vibe::analysis {

/**
 * @brief What an identifier names, as `Resolver::declarationOf` finds it.
 */
struct Declaration {
    /**
     * @brief Where the name is declared.
     */
    enum class Kind {
        /**
         * @brief A local variable of the enclosing function.
         */
        Local,
        /**
         * @brief A parameter of the enclosing function or lambda.
         */
        Parameter,
        /**
         * @brief An init-capture of the enclosing lambda.
         */
        Capture,
        /**
         * @brief A member of the enclosing class, reached through implicit `this`.
         */
        Field,
        /**
         * @brief A namespace-scope variable or static member.
         */
        Global,
        /**
         * @brief The callee of a call; see `callTargets`.
         */
        Function,
    };

    /**
     * @brief Where the name is declared.
     */
    Kind kind{};

    /**
     * @brief The declaring syntax node in the same file: a declaration, parameter, or capture.
     */
    std::optional<ts::Node> node;

    /**
     * @brief The initializer of a local or init-capture, or a parameter's default.
     */
    std::optional<ts::Node> initializer;

    /**
     * @brief The declared type, resolved, or nothing when it cannot be told.
     */
    std::optional<TypeRef> type;

    /**
     * @brief The qualified name of a field, global, or function; the plain name otherwise.
     */
    std::string name;

    /**
     * @brief The record that holds a field.
     */
    std::string record;

    /**
     * @brief Exact callable signature when this names one resolved function.
     */
    std::string identityKey;

    /**
     * @brief The primary template's signature for an explicit specialization or instantiation.
     */
    std::string specializationOf;
};

/**
 * @brief The functions a call may resolve to.
 */
struct CallTargets {
    /**
     * @brief The overloads that remain after filtering by arguments, receiver, and template arguments.
     */
    std::vector<Callable const*> candidates;

    /**
     * @brief Whether the remaining candidates return different types.
     */
    bool ambiguous{};

    /**
     * @brief Whether the call is to a member function.
     */
    bool member{};

    /**
     * @brief The qualified record the expression constructs, such as `::ns::Foo` for `Foo(1)`, `Foo{}`,
     * `new Foo`, or `Foo x(1)`; empty when it calls a function. Set even when the record declares no
     * constructors.
     */
    std::string constructs;
};

/**
 * @brief The names visible at a point: enclosing scopes for lookup, the enclosing class, template parameters.
 */
struct Scope {
    /**
     * @brief Qualified scopes to try, innermost first; the empty string is the global scope.
     */
    std::vector<std::string> lookup;

    /**
     * @brief The class whose members are visible through implicit `this`, or empty.
     */
    std::string record;

    /**
     * @brief Template parameter names in scope; types naming them stay dependent.
     */
    std::unordered_set<std::string> templateParams;

    /**
     * @brief The innermost namespace or class, such as `::api::Reader`; scope bindings apply when it encloses them.
     */
    std::string name;

    /**
     * @brief Where the scope starts in the file; bindings declared after it in the same file do not apply.
     */
    std::optional<std::size_t> byte;
};

/**
 * @brief How a resolver finds names beyond the scopes around them.
 */
struct NameLookup {
    /**
     * @brief The project's namespace aliases, using-declarations and -directives, and inline namespaces.
     */
    scope_lookup::ScopeLookup const* bindings{};

    /**
     * @brief The same type normalizer used for canonical model identities.
     */
    type_identity::TypeNormalizer const* normalizer{};

    /**
     * @brief The file, as the bindings' locations name it.
     */
    std::filesystem::path file;

    /**
     * @brief Whether a name that lookup cannot find may match the only same-named declaration in the project.
     *
     * Such matches are guesses, so they are off unless a spell asks for them; results found this way have `byName`
     * set.
     */
    bool nameFallback{};
};

/**
 * @brief Answers type and declaration questions about the expressions of one parsed file.
 *
 * Results come from local declarations in the file and from the project model; a question the rules
 * cannot answer gets nothing instead of a guess. Results are cached per node.
 */
class Resolver {
public:
    /**
     * @brief Creates a resolver for a file.
     *
     * @param index The project's lookup tables
     * @param rules Type rules for standard and registered templates
     * @param source The file's text; it must outlive the resolver
     * @param root The root of the file's syntax tree
     * @param lookup Scope bindings and fallbacks; without bindings, names resolve through enclosing scopes only
     */
    Resolver(
        ModelIndex const& index,
        std::unordered_map<std::string, TypeRule> const& rules,
        std::string_view source,
        ts::Node root,
        NameLookup lookup = {}
    );

    /**
     * @brief The type of an expression.
     *
     * @param node The expression
     * @param byName When the receiver's type is unknown, accept a type every same-named field, global, or
     * method in the project agrees on; such results have `byName` set
     * @return The type, or nothing
     */
    std::optional<TypeRef>
    typeOf(ts::Node node, bool byName = false);

    /**
     * @brief What an identifier names.
     *
     * @param identifier An identifier or field identifier
     * @param byName Let `auto` declarations take by-name types from their initializers, as `typeOf` does
     * @return The declaration, or nothing when the name is not found
     */
    std::optional<Declaration>
    declarationOf(ts::Node identifier, bool byName = false);

    /**
     * @brief The functions a call expression may call.
     *
     * @param call The call expression
     * @param byName When the receiver's type is unknown, consider every method with the name
     * @return The candidates
     */
    CallTargets
    callTargets(ts::Node call, bool byName = false);

    /**
     * @brief The names visible at a node.
     *
     * @param node The node
     * @return The scope
     */
    Scope const&
    scopeAt(ts::Node node);

    /**
     * @brief Resolves a written type in a scope: expands aliases and qualifies project records.
     *
     * @param written The type as written
     * @param scope The scope it was written in
     * @return The resolved type; names that resolve to nothing stay as written
     */
    TypeRef
    resolve(TypeRef const& written, Scope const& scope);

    /**
     * @brief The lookup scope of a qualified class or namespace name, such as a callable's scope.
     *
     * @param name The qualified name
     * @return The scope
     */
    Scope const&
    scopeOf(std::string const& name);

    /**
     * @brief Whether a call never returns: a `[[noreturn]]` function from the model.
     *
     * @param call The call expression
     * @return Whether the call does not return
     */
    bool
    isNoreturnCall(ts::Node call);

private:
    struct FieldMatch {
        Variable const* variable{};
        RecordInfo const* record{};
        std::unordered_map<std::string, TypeRef> bindings;
    };

    std::optional<TypeRef>
    computeType(ts::Node node, bool byName);

    std::optional<TypeRef>
    declaredType(
        ts::Node declaration,
        ts::Node declarator,
        std::optional<ts::Node> initializer,
        bool rangeFor,
        bool byName
    );

    std::optional<TypeRef>
    callResult(ts::Node call, bool byName);

    std::optional<TypeRef>
    constructedType(ts::Node callee);

    CallTargets
    constructorTargets(TypeRef const& type, std::size_t argc);

    CallTargets
    constructionTargets(ts::Node node);

    std::optional<TypeRef>
    returnTypeOf(Callable const& callable, std::unordered_map<std::string, TypeRef> bindings);

    std::optional<TypeRef>
    lambdaReturn(ts::Node lambda);

    std::optional<TypeRef>
    memberType(TypeRef const& base, std::string const& name);

    std::optional<TypeRef>
    derefType(TypeRef const& type);

    std::optional<TypeRef>
    arrowTarget(TypeRef const& type);

    std::optional<TypeRef>
    subscriptType(TypeRef const& type);

    std::optional<TypeRef>
    elementType(TypeRef const& type);

    std::optional<TypeRef>
    fromRule(TypeRef const& type, std::string const& result);

    [[nodiscard]] TypeRule const*
    ruleFor(TypeRef const& type) const;

    std::optional<FieldMatch>
    findField(
        std::string const& record,
        std::string const& name,
        std::unordered_map<std::string, TypeRef> bindings,
        int depth
    );

    std::vector<Callable const*>
    findMethods(
        std::string const& record,
        std::string const& name,
        std::unordered_map<std::string, TypeRef> bindings,
        std::unordered_map<std::string, TypeRef>& found,
        int depth
    );

    [[nodiscard]] std::unordered_map<std::string, TypeRef>
    bindingsFor(TypeRef const& type) const;

    std::optional<TypeRef>
    resolveName(TypeRef const& written, Scope const& scope, int depth);

    struct Anchor {
        std::uint32_t start{};
        std::uint32_t end{};
        ts::Node node;
        int parent{-1};
    };

    int
    anchorOf(ts::Node const& node);

    struct LocalEntry {
        ts::Node owner;
        std::uint32_t from{};
        std::uint32_t to{};
    };

    struct LocalIndex {
        std::unordered_map<std::string_view, std::vector<LocalEntry>> byName;
    };

    std::optional<Declaration>
    localDeclaration(ts::Node identifier, std::string_view name, bool byName);

    std::optional<Declaration>
    declarationIn(ts::Node const& node, std::string_view name, bool byName);

    LocalIndex const&
    localIndex(ts::Node const& function);

    [[nodiscard]] static std::optional<TypeRef>
    agree(std::vector<std::optional<TypeRef>> const& types);

    std::optional<TypeRef>
    parseResolved(std::string const& text, Scope const& scope);

    [[nodiscard]] scope_lookup::Resolution
    throughBindings(
        std::string_view name,
        Scope const& scope,
        std::function<bool(std::string const&)> const& exists
    ) const;

    void
    addAssociatedNamespaces(TypeRef const& type, std::vector<std::string>& namespaces, int depth) const;

    ModelIndex const& index_;
    std::unordered_map<std::string, TypeRule> const& rules_;
    std::string_view source_;
    ts::Node root_;
    NameLookup lookup_;
    NodeMap<std::optional<TypeRef>> types_;
    NodeMap<std::optional<TypeRef>> typesByName_;
    NodeMap<Scope> scopes_;
    std::unordered_map<std::string, Scope> namedScopes_;
    NodeMap<std::optional<TypeRef>> lambdaReturns_;
    NodeMap<LocalIndex> locals_;
    std::unordered_map<LocalEntry const*, std::optional<Declaration>> localDeclarations_;
    std::unordered_map<LocalEntry const*, std::optional<Declaration>> localDeclarationsByName_;
    std::vector<Anchor> anchors_;
    std::unordered_map<std::string, std::optional<Declaration>> nonLocals_;
    int depth_{};
};

}  // namespace vibe::analysis
