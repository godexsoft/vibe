#pragma once

#include "context/detail/reachability.hpp"
#include "context/symbol_resolver.hpp"
#include "core/types.hpp"

#include <cstddef>
#include <filesystem>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vibe::symbol_resolution::detail {

/**
 * @brief Follows bindings to the declaration one reference names.
 *
 * Large projects repeat one directive in thousands of files. Where a directive is written only matters when a later
 * step has bindings of that same file to prefer, so all other repetitions share one answer.
 */
class BindingLookup {
public:
    /**
     * @brief The place a name is looked up from.
     */
    struct Origin {
        /**
         * @brief The file the name is written in, or null when it does not matter.
         */
        std::filesystem::path const* file{};

        /**
         * @brief The number of the file, if it contains any bindings.
         */
        std::optional<std::size_t> fileId;

        /**
         * @brief The byte offset of the name; the file's own bindings after it do not apply.
         */
        std::optional<std::size_t> atByte;
    };

    /**
     * @brief Prepares the lookup of one reference.
     *
     * @param index The declared names and the bindings
     * @param reachability Tells which names no binding can lead to
     * @param kind The kind of declaration to find, or any
     * @param signature The signature to match, if the reference has one
     * @param preferRecordName Whether a record wins over its constructors
     */
    BindingLookup(
        TargetIndex const& index,
        Reachability& reachability,
        std::optional<DocumentationTarget> kind,
        std::optional<Function> const& signature,
        bool preferRecordName
    );

    /**
     * @brief Finds the declaration that a name leads to.
     *
     * @param selector The name as written
     * @param scope The scope the name is written in
     * @param origin The place the name is looked up from
     * @return The declaration, or why there is not exactly one
     */
    [[nodiscard]] Match
    find(std::string_view selector, std::string_view scope, Origin const& origin);

private:
    /**
     * @brief Bindings that all lead to the same name in the same scope, ordered by file.
     */
    struct Step {
        /**
         * @brief The positions of the bindings in the index.
         */
        std::span<std::size_t const> positions;

        /**
         * @brief The name they lead to.
         */
        std::string target;
    };

    /**
     * @brief A name reached during the lookup, with everything about it that holds in every file.
     */
    struct Name {
        /**
         * @brief The name to look up.
         */
        std::string selector;

        /**
         * @brief The scope to look it up in.
         */
        std::string scope;

        /**
         * @brief The number of bindings followed to reach it.
         */
        std::size_t depth{};

        /**
         * @brief What the name finds without following bindings.
         */
        Match direct;

        /**
         * @brief The positions that `declarations` refers to.
         */
        std::vector<std::size_t> positions;

        /**
         * @brief The using-declarations, aliases, and inline namespaces that apply to the name.
         */
        std::vector<Step> declarations;

        /**
         * @brief The using-directives that apply to the name.
         */
        std::vector<Step> directives;

        /**
         * @brief Known answers by the file and byte offset they depend on.
         */
        std::map<std::pair<std::optional<std::size_t>, std::optional<std::size_t>>, Match> matches;
    };

    /**
     * @brief The entry for a name, created on first use.
     *
     * @param selector The name to look up
     * @param scope The scope to look it up in
     * @param depth The number of bindings followed so far
     * @return The entry; it stays valid as long as this lookup
     */
    [[nodiscard]] Name&
    nameAt(std::string_view selector, std::string_view scope, std::size_t depth);

    /**
     * @brief The step that some bindings allow from a name.
     *
     * @param name The name to start from
     * @param positions Bindings with the same scope and target, ordered by file
     * @return The step, or nothing when it cannot lead to a declaration
     */
    [[nodiscard]] std::optional<Step>
    stepThrough(Name const& name, std::span<std::size_t const> positions);

    /**
     * @brief The bindings of a step that are written in one file.
     *
     * @param step The bindings to choose from
     * @param file The number of the file, if it contains any bindings
     * @return The positions of the bindings
     */
    [[nodiscard]] std::span<std::size_t const>
    writtenIn(Step const& step, std::optional<std::size_t> file) const;

    /**
     * @brief Whether the file a name is looked up from can change the answer.
     *
     * @param name The name to look up
     * @param file The number of the file, if it contains any bindings
     * @return Whether the answer has to be found for this file
     */
    [[nodiscard]] bool
    isFileRelevant(Name const& name, std::optional<std::size_t> file) const;

    /**
     * @brief Finds the declaration that a name leads to, reusing a known answer.
     *
     * @param name The name to look up; it remembers the answer
     * @param origin The place the name is looked up from
     * @return The declaration, or why there is not exactly one
     */
    [[nodiscard]] Match
    find(Name& name, Origin const& origin);

    /**
     * @brief Finds the declaration that a name leads to: directly, by declarations, then by directives.
     *
     * @param name The name to look up
     * @param origin The place the name is looked up from
     * @return The declaration, or why there is not exactly one
     */
    [[nodiscard]] Match
    search(Name const& name, Origin const& origin);

    /**
     * @brief Adds what some steps lead to; `Ambiguous` when that differs from @p resolved or from each other.
     *
     * @param name The name that the steps start from
     * @param steps The steps to follow
     * @param origin The place the name is looked up from
     * @param resolved What the lookup found so far
     * @return What the lookup found with these steps
     */
    [[nodiscard]] Match
    follow(Name const& name, std::vector<Step> const& steps, Origin const& origin, Match resolved);

    /**
     * @brief The name that a step leads to.
     *
     * @param name The name that the step starts from
     * @param step The step to take
     * @return The entry of the next name
     */
    [[nodiscard]] Name&
    nameAfter(Name const& name, Step const& step);

    /**
     * @brief Continues the lookup from the place where a binding is written.
     *
     * @param position The position of the binding in the index
     * @param next The name that the binding leads to
     * @return What that name leads to
     */
    [[nodiscard]] Match
    findThrough(std::size_t position, Name& next);

    /**
     * @brief Merges what one more binding leads to into what the lookup found so far.
     *
     * @param resolved What the lookup found so far
     * @param match What the binding leads to
     */
    static void
    combine(Match& resolved, Match const& match);

    TargetIndex const& index_;
    Reachability& reachability_;
    std::optional<DocumentationTarget> kind_;
    std::optional<Function> const& signature_;
    bool preferRecordName_;
    std::unordered_map<std::string, Name> names_;
};

}  // namespace vibe::symbol_resolution::detail
