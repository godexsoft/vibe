#pragma once

#include "core/string_view_type.hpp"
#include "core/types.hpp"
#include "util/string_hash.hpp"

#include <strong_type/implicitly_convertible_to.hpp>

#include <array>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

/**
 * @brief Expands names through namespace aliases, using-declarations, using-directives, and inline namespaces.
 * @ingroup vibe_context
 */
namespace vibe::scope_lookup {

/**
 * @brief A name as written in source, such as `read`, `sa::Widget`, or `::api::Widget`.
 */
using WrittenName = core::StringViewType<struct written_name_t, strong::implicitly_convertible_to<std::string_view>>;

/**
 * @brief Where a name is written; bindings declared later in the same file do not apply to it.
 */
struct Position {
    /**
     * @brief The file that contains the name.
     */
    std::filesystem::path file;

    /**
     * @brief The name's byte offset, or nothing to accept every binding in the file.
     */
    std::optional<std::size_t> byte;
};

/**
 * @brief Qualified names that a written name may refer to through scope bindings.
 *
 * Each group lists the spellings one binding allows, innermost scope first, so at most one of them names a
 * declaration. Groups that name different declarations make the name ambiguous.
 */
struct Expansion {
    /**
     * @brief Groups from namespace aliases, using-declarations, and inline namespaces.
     */
    std::vector<std::vector<std::string>> declarations;

    /**
     * @brief Groups from using-directives, which apply only when no other binding finds the name.
     */
    std::vector<std::vector<std::string>> directives;
};

/**
 * @brief The outcome of resolving a name through scope bindings.
 */
struct Resolution {
    /**
     * @brief The qualified name of the single declaration found, if any.
     */
    std::optional<std::string> name;

    /**
     * @brief Whether bindings found several different declarations.
     */
    bool ambiguous{};
};

/**
 * @brief Scope bindings of scanned sources, indexed for lookup.
 *
 * The bindings follow C++ visibility: a binding applies inside the scope that declares it, after its declaration
 * in its own file. Bindings from the name's own file come before bindings from other files, which may belong to
 * unrelated translation units. Several threads may resolve names at once.
 */
class ScopeLookup {
public:
    /**
     * @brief Tells whether a qualified name, such as `::api::read`, names a declaration.
     */
    using NamePredicate = std::function<bool(std::string const&)>;

    /**
     * @brief Indexes bindings, such as a merged context's `scopeBindings`.
     *
     * Large projects repeat the same using-directives in many files, so most candidate names lead nowhere. Names
     * that @p known rejects are left out of every expansion, which keeps the caches small.
     *
     * @param bindings The bindings; they must outlive the lookup
     * @param known Whether a name can name a declaration of any kind; empty to keep every name
     */
    explicit ScopeLookup(std::vector<Context::ScopeBinding> const& bindings, NamePredicate known = {});

    /**
     * @brief The names @p name may refer to through bindings visible from @p scope.
     *
     * @param name The name as written, such as `read`, `sa::Widget`, or `::api::Widget`
     * @param scope The qualified scope in which the name is written, such as `::client`
     * @param position Where the name is written
     * @return Expansions from bindings in the name's own file, then from other files
     */
    [[nodiscard]] std::array<Expansion, 2>
    expand(WrittenName name, ScopeName scope, Position const& position) const;

    /**
     * @brief Resolves a name through bindings, testing candidate names with @p exists.
     *
     * Tries the name's own file before other files, and using-directives only after other bindings.
     *
     * @param name The name as written
     * @param scope The qualified scope in which the name is written
     * @param position Where the name is written
     * @param exists Whether a qualified name, such as `::api::read`, names a declaration of the wanted kind; it must
     * reject every name the lookup's own predicate rejects
     * @return The single declaration found, or why there is none
     */
    [[nodiscard]] Resolution
    resolve(WrittenName name, ScopeName scope, Position const& position, NamePredicate const& exists) const;

    /**
     * @brief Drops cached expansions after the names accepted by the lookup's predicate changed.
     *
     * No other thread may use the lookup meanwhile.
     */
    void
    clearCache();

private:
    /**
     * @brief Where the bindings behind a contribution are written.
     */
    struct Sites {
        /**
         * @brief Positions in `bindings_`, ordered by file and then by position.
         */
        std::vector<std::size_t> byFile;

        /**
         * @brief The first binding.
         */
        std::size_t first{};

        /**
         * @brief The first binding outside the first binding's file, if any.
         */
        std::optional<std::size_t> firstElsewhere;
    };

    /**
     * @brief A using-directive, however many times the sources repeat it in the same scope.
     */
    struct Directive {
        std::size_t binding{};
        std::shared_ptr<Sites const> sites;
    };

    /**
     * @brief The group that bindings contribute to a name, before the name's position selects bindings.
     */
    struct Contribution {
        std::shared_ptr<Sites const> sites;
        bool directive{};
        std::vector<std::string> group;
    };

    /**
     * @brief Contributions that apply at a position, from its own file and then from other files.
     */
    using Applicable = std::array<std::vector<Contribution const*>, 2>;

    /**
     * @brief The names one binding stands for, before and after following the bindings those names meet.
     */
    struct Targets {
        std::vector<std::string> spelled;
        std::vector<Contribution> const* nested{};
    };

    [[nodiscard]] std::shared_ptr<Sites const>
    sitesOf(std::vector<std::size_t> bindings) const;

    [[nodiscard]] std::vector<Contribution> const&
    contributions(std::string_view name, std::string_view scope, unsigned depth) const;

    void
    addDirective(
        Directive const& directive,
        std::string_view name,
        std::string_view scope,
        unsigned depth,
        std::vector<Contribution>& result
    ) const;

    [[nodiscard]] std::array<Expansion, 2> const&
    cachedExpansion(std::string_view name, std::string_view scope, Position const& position) const;

    [[nodiscard]] Applicable
    applicableAt(std::vector<Contribution> const& contributions, Position const& position) const;

    [[nodiscard]] Targets
    targetsOf(Context::ScopeBinding const& binding, std::string_view rest, unsigned depth) const;

    void
    appendTargets(std::vector<std::string>& group, Targets const& targets, Applicable const& nested) const;

    std::vector<Context::ScopeBinding> const& bindings_;
    NamePredicate known_;
    std::unordered_map<std::string, std::vector<std::size_t>, util::StringHash, std::equal_to<>> byName_;
    std::vector<std::size_t> inlineNamespaces_;
    std::vector<Directive> directives_;
    std::unordered_set<std::string, util::StringHash, std::equal_to<>> nestedScopes_;
    std::unordered_map<std::string, std::vector<std::size_t>> positionsByFile_;
    std::unordered_map<std::string, std::size_t> fileIds_;
    std::vector<std::size_t> fileOfBinding_;
    // Lookups from several threads share these caches; an entry never changes once inserted.
    mutable std::shared_mutex cacheMutex_;

    mutable std::unordered_map<std::string, std::array<Expansion, 2>> expansionCache_;
    mutable std::unordered_map<std::string, std::vector<Contribution>> contributionCache_;
};

}  // namespace vibe::scope_lookup
