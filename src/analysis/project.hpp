#pragma once

#include "analysis/flow.hpp"
#include "analysis/model_index.hpp"
#include "analysis/node_key.hpp"
#include "analysis/resolver.hpp"
#include "context/declaration_digests.hpp"
#include "core/types.hpp"
#include "parse/source_processing.hpp"
#include "parse/source_scan.hpp"
#include "relic/store.hpp"
#include "util/treesitter.hpp"
#include "util/treesitter_node.hpp"

#include <strong_type/type.hpp>

#include <atomic>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace vibe::analysis {

/**
 * @brief Unqualified names of calls that never return, such as `Throw` or `abort`.
 */
using ExitCalls = strong::type<std::vector<std::string>, struct exit_calls_t>;

/**
 * @brief Names of assertions that end the path when their condition is the literal `false` or `0`, such as `assert`.
 */
using AssertCalls = strong::type<std::vector<std::string>, struct assert_calls_t>;

class Project;

/**
 * @brief The result of `Project::update`.
 */
struct ProjectUpdate {
    /**
     * @brief The project with the current content; nothing when no file changed.
     */
    std::shared_ptr<Project> project;

    /**
     * @brief The files that are new or have another text; the first update of a loaded project lists all that were
     * named.
     */
    std::vector<std::filesystem::path> changed;

    /**
     * @brief The files that no longer exist.
     */
    std::vector<std::filesystem::path> removed;

    /**
     * @brief Whether a declaration or its documentation may have changed, so that answers about other files can differ.
     */
    bool declarationsChanged{};
};

/**
 * @brief A scanned project: its merged model, the syntax trees spells ask about, and lazily built indexes.
 *
 * Nothing is typed or flow-analysed until a spell asks; answers are cached for the project's lifetime.
 * Several threads may query a project at once when each holds `File::mutex` around queries on that file.
 * Changing the type rules or flow policy while a `Concurrent` guard is alive is an error.
 * @ingroup vibe_analysis
 */
class Project {
public:
    /**
     * @brief How a project is loaded: the options of its scan.
     */
    using Options = parse::SourceProcessingOptions;

    /**
     * @brief A source file the project has parsed, with its per-file caches.
     */
    struct File {
        /**
         * @brief The normalized path.
         */
        std::filesystem::path path;

        /**
         * @brief The file's text.
         */
        std::string source;

        /**
         * @brief The syntax tree of `source`.
         */
        std::shared_ptr<ts::Tree> tree;

        /**
         * @brief Type and declaration answers for this file, created on first use.
         */
        std::unique_ptr<Resolver> resolver;

        /**
         * @brief Flows by function or lambda node.
         */
        NodeMap<std::unique_ptr<Flow>> flows;

        /**
         * @brief Held around queries that use `resolver` or `flows`; recursive, since a flow's classifier may ask
         * for types in the same file.
         */
        std::recursive_mutex mutex;
    };

    /**
     * @brief Marks queries running on several threads; type rules and flow policy must not change meanwhile.
     */
    class Concurrent {
    public:
        /**
         * @brief Starts concurrent use.
         *
         * @param project The project
         */
        explicit Concurrent(Project& project);

        Concurrent(Concurrent const&) = delete;
        Concurrent(Concurrent&&) = delete;
        Concurrent&
        operator=(Concurrent const&) = delete;
        Concurrent&
        operator=(Concurrent&&) = delete;

        /**
         * @brief Ends concurrent use; the type rules and flow policy may change again once no guard is alive.
         */
        ~Concurrent();

    private:
        Project& project_;
    };

    /**
     * @brief Lets only `Project` itself construct projects, although `std::make_shared` needs a public constructor.
     */
    class Key {
        friend class Project;

        explicit Key() = default;
    };

    /**
     * @brief Makes an empty project; use `load`.
     *
     * @param key Shows that `Project` asks for it
     */
    explicit Project(Key key);

    /**
     * @brief Scans files in parallel and merges their declarations.
     *
     * @param files The files to scan
     * @param options What to resolve and which trees to keep
     * @return The project, or the first failure
     */
    [[nodiscard]] static std::expected<std::shared_ptr<Project>, std::string>
    load(std::vector<SourceFile> const& files, Options const& options);

    /**
     * @brief Makes a project that knows the current content of some files.
     *
     * The new project answers as one that is loaded anew, and keeps the type rules and flow policy of this one. This
     * one stays as it is, so its nodes and flows remain valid. New files keep a sorted list of files sorted, and are
     * added at the end otherwise.
     *
     * The first update scans all files and cannot tell which of @p files differ; later ones scan only changed files.
     * Fails while a `Concurrent` guard is alive.
     *
     * @param files The files that were edited, added, or removed; naming an unchanged file does no harm
     * @return The new project and what changed, or the first failure
     */
    [[nodiscard]] std::expected<ProjectUpdate, std::string>
    update(std::vector<std::filesystem::path> const& files);

    /**
     * @brief Saves the project as a relic, so that loading the same files later needs no scan.
     *
     * `load` does this itself; this is for a project that was updated since.
     *
     * @return Nothing when there is a relic for the current files now, or why there is none, for example because no
     * update made this project, or a file changed since the update or a moment ago
     */
    [[nodiscard]] std::expected<void, std::string>
    save() const;

    /**
     * @brief The merged model.
     *
     * @return The context
     */
    [[nodiscard]] Context const&
    context() const;

    /**
     * @brief The files the project was loaded from, as given.
     *
     * @return The paths
     */
    [[nodiscard]] std::vector<std::filesystem::path> const&
    inputs() const;

    /**
     * @brief A file's tree and caches, parsing the file the first time it is asked for.
     *
     * @param path The file, absolute or relative to the working directory
     * @return The file, or why it could not be read or parsed
     */
    [[nodiscard]] std::expected<File*, std::string>
    file(std::filesystem::path const& path);

    /**
     * @brief A file's text, without parsing the file.
     *
     * @param path The file, absolute or relative to the working directory
     * @return The text, the same that `file` gives, or why the file could not be read
     */
    [[nodiscard]] std::expected<std::reference_wrapper<std::string const>, std::string>
    source(std::filesystem::path const& path);

    /**
     * @brief Parses files in parallel, for spells that will ask for all of their trees. Skips files with an error, which
     * `file` reports.
     *
     * @param paths The files
     */
    void
    parse(std::vector<std::filesystem::path> const& paths);

    /**
     * @brief The digests of declarations, built on first use.
     *
     * @return The digests
     */
    [[nodiscard]] DeclarationDigests const&
    declarationDigests();

    /**
     * @brief Where the project keeps its relics.
     *
     * @return The store, or nothing when it keeps none
     */
    [[nodiscard]] std::optional<relic::Store> const&
    relics() const;

    /**
     * @brief The file a tree belongs to.
     *
     * @param tree A tree from `file()`
     * @return The file, or nothing for trees the project does not own
     */
    [[nodiscard]] File*
    fileOf(ts::Tree const* tree);

    /**
     * @brief The lookup tables, built on first use.
     *
     * @return The index
     */
    [[nodiscard]] ModelIndex const&
    index();

    /**
     * @brief The resolver of a file.
     *
     * @param file A file of this project
     * @return The resolver
     */
    [[nodiscard]] Resolver&
    resolver(File& file);

    /**
     * @brief The flow of a function or lambda, built on first use.
     *
     * @param file The file that holds it
     * @param function The function definition or lambda expression
     * @return The flow
     */
    [[nodiscard]] Flow const&
    flow(File& file, ts::Node const& function);

    /**
     * @brief Adds or replaces a type rule; later lookups use it. Adding an identical rule changes nothing.
     *
     * @param rule The rule
     */
    void
    addTypeRule(TypeRule rule);

    /**
     * @brief Sets the unqualified names of calls that never return, in addition to `[[noreturn]]` ones.
     *
     * @param names The callee names, such as `Throw` or `abort`
     */
    void
    setExitCalls(ExitCalls const& names);

    /**
     * @brief Sets the names of assertions that end the path when their condition is the literal `false` or `0`.
     *
     * `assert(false)` and `ASSERT(false, "unreachable")` mark code that never continues, while the same
     * assertions with any other condition return normally.
     *
     * @param names The callee names, such as `assert` or `ASSERT`
     */
    void
    setAssertCalls(AssertCalls const& names);

    /**
     * @brief Replaces the call policy used to build flows, clearing flows built under the previous policy.
     *
     * Use this when independent checks share a project but need different exit and assertion rules.
     * The Lua binding resolves existing flow handles against the current policy on their next query; replacing
     * the policy with the same one keeps existing flows.
     *
     * @param exits Calls that never return
     * @param assertions Assertions that end a path for a literal false condition
     */
    void
    replaceFlowPolicy(ExitCalls const& exits, AssertCalls const& assertions);

private:
    void
    beforePolicyChange() const;

    void
    clearFlows();

    void
    resetResolvers();

    void
    keep(parse::ProcessedFile file);

    Options options_;
    std::shared_ptr<parse::SourceScan> scan_;
    Context context_;
    std::vector<std::filesystem::path> inputs_;
    mutable std::shared_mutex filesMutex_;
    std::unordered_map<std::string, std::unique_ptr<File>> files_;
    std::unordered_map<ts::Tree const*, File*> byTree_;
    std::unordered_map<std::string, std::unique_ptr<std::string const>> sources_;
    std::once_flag digestsOnce_;
    std::unique_ptr<DeclarationDigests> digests_;
    std::once_flag indexOnce_;
    std::unique_ptr<ModelIndex> index_;
    std::once_flag lookupOnce_;
    std::unique_ptr<scope_lookup::ScopeLookup> scopeLookup_;
    std::unique_ptr<type_identity::TypeNormalizer> normalizer_;
    std::unordered_map<std::string, TypeRule> rules_ = defaultTypeRules();
    std::atomic<int> concurrent_{0};

    static constexpr auto kAbort = "abort";
    static constexpr auto kTerminate = "terminate";
    static constexpr auto kExit = "exit";
    static constexpr auto kUnderscoreExit = "_Exit";
    static constexpr auto kQuickExit = "quick_exit";
    static constexpr auto kUnreachable = "unreachable";

    std::unordered_set<std::string> exitCalls_{kAbort, kTerminate, kExit, kUnderscoreExit, kQuickExit, kUnreachable};
    std::unordered_set<std::string> assertCalls_;
};

/**
 * @brief The key a project files a path under: absolute and lexically normal.
 *
 * @param path The path
 * @return The key
 */
[[nodiscard]] std::string
fileKey(std::filesystem::path const& path);

/**
 * @brief The key of a path that is relative to a given directory; use it for many paths, since asking for the working
 * directory takes longer than making a key.
 *
 * @param path The path
 * @param directory The absolute directory that a relative path starts from
 * @return The key
 */
[[nodiscard]] std::string
fileKey(std::filesystem::path const& path, std::filesystem::path const& directory);

}  // namespace vibe::analysis
