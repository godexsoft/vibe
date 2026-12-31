#pragma once

#include "core/types.hpp"
#include "relic/store.hpp"
#include "util/treesitter.hpp"

#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

/**
 * @brief Parses C++ source and extracts documentation contexts.
 *
 * Exposes syntax-tree parsing and source processing for callers that work with text or source files.
 * @ingroup vibe_parse
 */
namespace vibe::parse {

/**
 * @brief Parses C++ source into a syntax tree.
 *
 * @param source The source text; it must outlive the tree's nodes
 * @return The tree, or a description of the failure, such as an empty source
 */
std::expected<ts::Tree, std::string>
parseCpp(SourceText const& source);

/**
 * @brief Extracts the entities and documentation of one source, or the page of a Markdown file.
 *
 * @param source The source text
 * @param path The file the source was read from; a Markdown extension makes it an authored page
 * @param resolution Whether to resolve documentation now or leave it for after merging
 * @return The extracted context, or a description of the failure
 *
 * @code{.cpp}
 * // vibe: compile
 * auto context = vibe::parse::extractContext(
 *     vibe::SourceText{"int answer() { return 42; }"}, "answer.cpp"
 * ).value();
 * [[maybe_unused]] auto functionCount = context.functions.size();
 * @endcode
 */
std::expected<Context, std::string>
extractContext(
    SourceText source,
    std::filesystem::path const& path = {},
    DocumentationResolution resolution = DocumentationResolution::Immediate
);

/**
 * @brief Extracts the entities of one source from a tree already parsed from it.
 *
 * @param source The source text the tree was parsed from
 * @param path The file the source was read from
 * @param resolution Whether to resolve documentation now or leave it for after merging
 * @param tree The source's syntax tree
 * @return The extracted context, or a description of the failure
 */
std::expected<Context, std::string>
extractContext(
    SourceText source,
    std::filesystem::path const& path,
    DocumentationResolution resolution,
    ts::Tree const& tree
);

/**
 * @brief How `processSources` reads a set of files.
 */
struct SourceProcessingOptions {
    /**
     * @brief Share a member group's documentation with its undocumented members.
     */
    bool distributeGroupDocs{};

    /**
     * @brief Resolve documentation references after merging; callers that only need declarations skip it.
     */
    bool resolveDocumentation{true};

    /**
     * @brief Base directory for Markdown page IDs; empty uses the working directory.
     */
    std::filesystem::path markdownRoot;

    /**
     * @brief The relics of the project, which also saves the result; nothing neither uses nor saves any.
     */
    std::optional<relic::Store> relics;

    /**
     * @brief Chooses the C++ files whose source text and syntax tree are kept; none are kept when empty.
     */
    std::function<bool(std::filesystem::path const&)> keepTree;
};

/**
 * @brief A source file kept with its syntax tree after processing.
 */
struct ProcessedFile {
    /**
     * @brief The path the file was read from.
     */
    std::filesystem::path path;

    /**
     * @brief The file's text.
     */
    std::string source;

    /**
     * @brief The tree parsed from `source`.
     */
    std::shared_ptr<ts::Tree const> tree;
};

/**
 * @brief The merged context of a set of files, and the files whose trees were kept.
 */
struct ProcessedSources {
    /**
     * @brief The merged context.
     */
    Context context;

    /**
     * @brief The files `SourceProcessingOptions::keepTree` chose, in input order.
     */
    std::vector<ProcessedFile> files;
};

/**
 * @brief Reads, extracts, and merges several source files in parallel, keeping chosen syntax trees.
 *
 * With `relics`, the merged context of an earlier scan answers when neither the request nor any file changed
 * since. Otherwise the files are scanned and the result is saved.
 *
 * @param files The files to process
 * @param options What to resolve and which trees to keep
 * @return The merged context with the kept files, or the first failure
 */
std::expected<ProcessedSources, std::string>
processSources(std::vector<SourceFile> const& files, SourceProcessingOptions const& options);

/**
 * @brief Reads, extracts, and merges several source files in parallel.
 *
 * @param files The files to process
 * @param distributeGroupDocs Whether to share a member group's documentation with its undocumented members
 * @return The merged context, or the first failure
 */
std::expected<Context, std::string>
processSourceFiles(std::vector<SourceFile> const& files, bool distributeGroupDocs = false);

}  // namespace vibe::parse
