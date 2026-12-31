#include "parse/source_processing.hpp"

#include "core/types.hpp"
#include "parse/detail/context_extraction.hpp"
#include "parse/source_scan.hpp"
#include "util/monadic_pipe.hpp"
#include "util/treesitter.hpp"
#include "util/treesitter_node.hpp"

#include <fn/transform.hpp>

#include <exception>
#include <expected>
#include <filesystem>
#include <format>
#include <string>
#include <utility>
#include <vector>

namespace vibe::parse {
namespace {

constexpr auto kEmptyParseSourceError = "Cannot parse empty source string";
constexpr auto kMissingSyntaxTreeError = "Tree-sitter did not produce a C++ syntax tree";
constexpr auto kParseSourceError = "Error parsing C++ source: {}";
constexpr auto kUnknownParseSourceError = "Unknown error parsing C++ source";
constexpr auto kNoSourceFilesError = "No source files provided";

}  // namespace

std::expected<ts::Tree, std::string>
parseCpp(SourceText const& source)
{
    if (source.value_of().empty())
        return std::unexpected(kEmptyParseSourceError);

    try {
        ts::Parser parser;
        auto tree = parser.parseString(source.value_of(), ts::Language(tree_sitter_cpp()));
        if (tree.raw() == nullptr)
            return std::unexpected(kMissingSyntaxTreeError);

        return tree;
    } catch (std::exception const& e) {
        return std::unexpected(std::format(kParseSourceError, e.what()));
    } catch (...) {
        return std::unexpected(kUnknownParseSourceError);
    }
}

std::expected<Context, std::string>
extractContext(SourceText source, std::filesystem::path const& path, DocumentationResolution resolution)
{
    return detail::extractContext(std::move(source), path, resolution, nullptr);
}

std::expected<Context, std::string>
extractContext(
    SourceText source,
    std::filesystem::path const& path,
    DocumentationResolution resolution,
    ts::Tree const& tree
)
{
    return detail::extractContext(std::move(source), path, resolution, &tree);
}

std::expected<Context, std::string>
processSourceFiles(std::vector<SourceFile> const& files, bool distributeGroupDocs)
{
    return processSources(files, {.distributeGroupDocs = distributeGroupDocs})
        | fn::transform([](ProcessedSources&& processed) { return std::move(processed).context; });
}

std::expected<ProcessedSources, std::string>
processSources(std::vector<SourceFile> const& files, SourceProcessingOptions const& options)
{
    if (files.empty())
        return std::unexpected(kNoSourceFilesError);

    try {
        auto scanned = SourceScan(options).update(files, {});
        if (!scanned.has_value())
            return std::unexpected(std::move(scanned).error());

        // A first scan always has a result.
        return std::move(*scanned).value_or(SourceUpdate{}).sources;
    } catch (std::exception const& e) {
        return std::unexpected(e.what());
    }
}

}  // namespace vibe::parse
