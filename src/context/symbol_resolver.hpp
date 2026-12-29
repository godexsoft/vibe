#pragma once

#include "context/type_identity.hpp"
#include "core/string_view_type.hpp"
#include "core/types.hpp"
#include "util/string_hash.hpp"

#include <strong_type/implicitly_convertible_to.hpp>

#include <cstddef>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

/**
 * @brief Resolves documentation references to declarations in a merged context.
 */
namespace vibe::symbol_resolution {

/**
 * @brief A symbol name or selector as written in documentation, such as `Widget::run` or `read(int)`.
 */
using SymbolSelector =
    core::StringViewType<struct symbol_selector_t, strong::implicitly_convertible_to<std::string_view>>;

/**
 * @brief A declaration that may satisfy a documentation reference.
 */
struct Candidate {
    /**
     * @brief Canonical callable identity shared with declaration merging.
     */
    std::string identityKey;

    /**
     * @brief Declaration and definition ranges.
     */
    std::vector<SourceRange> const* locations{};

    /**
     * @brief Documentation attached to the candidate.
     */
    std::optional<Document>* doc{};

    /**
     * @brief Callable parameters, when applicable.
     */
    std::vector<Parameter> const* parameters{};

    /**
     * @brief Template parameters, when applicable.
     */
    std::vector<TemplateParameter> const* templateParameters{};

    /**
     * @brief Callable qualifiers, when applicable.
     */
    CallableQualifiers const* qualifiers{};

    /**
     * @brief Whether this candidate is const-qualified.
     */
    bool isConst{};

    /**
     * @brief Preferred source range for the candidate.
     */
    SourceRange const* primary{};
};

/**
 * @brief Candidates indexed by name.
 */
using NameIndex = std::unordered_map<std::string, std::vector<Candidate>, util::StringHash, std::equal_to<>>;

/**
 * @brief Using-declarations, namespace aliases, and inline namespaces available to name lookup.
 */
struct ScopeBindingIndex {
    /**
     * @brief All bindings, in context order.
     */
    std::vector<Context::ScopeBinding> bindings;

    /**
     * @brief Positions in `bindings` of aliases and using-declarations, keyed by the name they introduce.
     */
    std::unordered_map<std::string, std::vector<std::size_t>, util::StringHash, std::equal_to<>> byName;

    /**
     * @brief Positions in `bindings` of inline namespaces, which apply to any name in their enclosing namespace.
     */
    std::vector<std::size_t> inlineNamespaces;

    /**
     * @brief The first position in `bindings` of every distinct `using namespace` directive.
     *
     * Directives are distinct when their scope or target differs; large projects repeat many. They apply only when
     * ordinary lookup fails.
     */
    std::vector<std::size_t> distinctDirectives;

    /**
     * @brief For every entry of `distinctDirectives`, the positions of all its repetitions, ordered by file.
     */
    std::vector<std::vector<std::size_t>> directiveGroups;

    /**
     * @brief Numbers the files that contain bindings.
     */
    std::unordered_map<std::filesystem::path, std::size_t> files;

    /**
     * @brief For every entry of `bindings`, the number of its file.
     */
    std::vector<std::size_t> fileIds;
};

/**
 * @brief What a binding puts in place of its scope, or of the name it introduces.
 */
struct BindingRewrite {
    /**
     * @brief The name that takes the replaced one's place.
     */
    std::string target;

    /**
     * @brief Whether the binding is a `using namespace` directive.
     */
    bool isDirective{};

    /**
     * @brief Whether the binding introduces a name, rather than opening its scope to another namespace.
     */
    bool introducesName{};

    /**
     * @brief Compares all fields.
     *
     * @return Whether both rewrites are the same
     */
    bool
    operator==(BindingRewrite const&) const = default;
};

/**
 * @brief Name indexes for each documentation target kind, with the scope bindings used to search them.
 */
struct TargetIndex {
    /**
     * @brief Candidates by target kind.
     */
    std::unordered_map<DocumentationTarget, NameIndex> names;

    /**
     * @brief The names in `names` by their last component.
     */
    std::unordered_map<std::string, std::unordered_set<std::string>, util::StringHash, std::equal_to<>> lastComponents;

    /**
     * @brief Hashes of every name in `names`, and of what remains of it after dropping leading components.
     */
    std::unordered_set<std::size_t> nameSuffixes;

    /**
     * @brief Distinct rewrites, by the same hashes of every scope or name that a binding replaces.
     */
    std::unordered_map<std::size_t, std::vector<BindingRewrite>> rewrites;

    /**
     * @brief Bindings that make names visible in other scopes.
     */
    ScopeBindingIndex scopes;

    /**
     * @brief Canonical type spellings used to match overload selectors, when built from a context.
     */
    std::optional<type_identity::TypeNormalizer> types;

    /**
     * @brief Scanned records by their canonical owner key, such as `::api::Box<$1>`; empty when ambiguous.
     */
    std::unordered_map<std::string, std::string, util::StringHash, std::equal_to<>> recordsByKey;
};

/**
 * @brief Outcome of looking up a documentation reference.
 */
enum class Resolution {
    /**
     * @brief Found one candidate.
     */
    Found,
    /**
     * @brief Found no candidate.
     */
    Missing,
    /**
     * @brief Found multiple candidates.
     */
    Ambiguous,
    /**
     * @brief The reference syntax is invalid.
     */
    Invalid,
};

/**
 * @brief A lookup outcome and its matching candidate, when found.
 */
struct Match {
    /**
     * @brief The lookup outcome.
     */
    Resolution resolution{Resolution::Invalid};

    /**
     * @brief The unique candidate, when resolution succeeds.
     */
    Candidate const* candidate{};
};

/**
 * @brief Returns the preferred declaration or definition range.
 *
 * @param locations The candidate ranges.
 * @return The preferred range, or null if none exist.
 */
SourceRange const*
primaryLocation(std::vector<SourceRange> const& locations);

/**
 * @brief Checks whether a name contains a scope qualifier.
 *
 * @param name The name to inspect.
 * @return Whether the name is qualified.
 */
bool
isQualifiedName(std::string_view name);

/**
 * @brief Builds candidate indexes for requested reference kinds.
 *
 * @param context The merged context to index.
 * @param allSymbols Whether to index all symbols.
 * @param requested The requested target kinds.
 * @return The populated target index.
 */
TargetIndex
buildTargetIndex(Context& context, bool allSymbols, std::unordered_set<DocumentationTarget> const& requested);

/**
 * @brief Finds a candidate by selector and optional signature.
 *
 * @param index The candidate index.
 * @param selector The name or selector to find.
 * @param scope The current lookup scope.
 * @param file The referencing source file.
 * @param kind The requested target kind, if any.
 * @param signature The requested callable signature, if any.
 * @param preferRecordName Whether to favor records with this name.
 * @param atByte The reference's byte offset; bindings later in the same file do not apply.
 * @return The lookup result.
 */
Match
findNamed(
    TargetIndex const& index,
    SymbolSelector selector,
    ScopeName scope,
    SourceFile const& file,
    std::optional<DocumentationTarget> kind,
    std::optional<Function> const& signature,
    bool preferRecordName = false,
    std::optional<std::size_t> atByte = std::nullopt
);

/**
 * @brief Finds a symbol reference in the current scope.
 *
 * @param index The candidate index.
 * @param target The reference target.
 * @param scope The current lookup scope.
 * @param file The referencing source file.
 * @param preferRecordName Whether to favor records with this name.
 * @param atByte The reference's byte offset; bindings later in the same file do not apply.
 * @return The lookup result.
 */
Match
findSymbol(
    TargetIndex const& index,
    SymbolSelector target,
    ScopeName scope,
    SourceFile const& file,
    bool preferRecordName = false,
    std::optional<std::size_t> atByte = std::nullopt
);

/**
 * @brief Finds a unique symbol by its unqualified name.
 *
 * @param index The candidate index.
 * @param name The unqualified name to find.
 * @return The lookup result.
 */
Match
findUniqueUnqualifiedSymbol(TargetIndex const& index, std::string_view name);

/**
 * @brief Resolves a documentation reference to a symbol.
 *
 * @param index The candidate index.
 * @param target The reference target.
 * @param scope The current lookup scope.
 * @param file The referencing source file.
 * @param atByte The reference's byte offset; bindings later in the same file do not apply.
 * @return The lookup result.
 */
Match
findReferenceSymbol(
    TargetIndex const& index,
    SymbolSelector target,
    ScopeName scope,
    SourceFile const& file,
    std::optional<std::size_t> atByte = std::nullopt
);

}  // namespace vibe::symbol_resolution
