#include "parse/source_processing.hpp"

#include "context/context_merger.hpp"
#include "core/execution.hpp"
#include "core/profile.hpp"
#include "core/types.hpp"
#include "core/warnings.hpp"
#include "parse/detail/context_extraction.hpp"
#include "util/file_io.hpp"
#include "util/monadic_pipe.hpp"
#include "util/treesitter.hpp"
#include "util/treesitter_node.hpp"

#include <fn/and_then.hpp>
#include <fn/transform.hpp>
#include <fn/transform_error.hpp>
#include <spdlog/spdlog.h>

#include <cstddef>
#include <exception>
#include <filesystem>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace vibe::parse {
namespace {

constexpr auto kEmptyParseSourceError = "Cannot parse empty source string";
constexpr auto kMissingSyntaxTreeError = "Tree-sitter did not produce a C++ syntax tree";
constexpr auto kParseSourceError = "Error parsing C++ source: {}";
constexpr auto kUnknownParseSourceError = "Unknown error parsing C++ source";
constexpr auto kReadFileError = "Error reading file '{}': {}";
constexpr auto kSkippingEmptySourceLog = "Skipping empty source file: {}";
constexpr auto kProcessFileError = "Error processing file '{}': {}";
constexpr auto kNoSourceFilesError = "No source files provided";
constexpr auto kTextFormat = "{}";
constexpr auto kNoContextsError = "No valid contexts extracted from provided files";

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

static std::expected<std::optional<Context>, std::string>
processSourceFile(SourceFile const& file, SourceProcessingOptions const& options, ProcessedFile& kept)
{
    auto const& path = file.value_of();
    auto describeReadError = [&](std::string const& error) {
        return std::format(kReadFileError, path.string(), error);
    };
    auto describeProcessError = [&](std::string const& error) {
        return std::format(kProcessFileError, path.string(), error);
    };
    auto parseSource = [&](std::string&& source) -> std::expected<std::optional<Context>, std::string> {
        if (source.empty()) {
            core::warn(std::format(kSkippingEmptySourceLog, path.string()));
            return std::nullopt;
        }

        auto wrapContext = [](Context&& context) { return std::optional{std::move(context)}; };
        if (!options.keepTree || detail::isMarkdown(path) || !options.keepTree(path)) {
            return detail::extractContext(
                       SourceText{std::move(source)},
                       path,
                       DocumentationResolution::Deferred,
                       nullptr,
                       options.markdownRoot
                   )
                | fn::transform(wrapContext)
                | fn::transform_error(describeProcessError);
        }

        auto tree = [&] {
            core::profile::Timer const timer("parse");
            return parseCpp(SourceText{source});
        }();
        if (not tree.has_value())
            return std::unexpected(describeProcessError(tree.error()));

        kept.path = path;
        kept.tree = std::make_shared<ts::Tree const>(std::move(*tree));
        kept.source = source;
        return extractContext(SourceText{std::move(source)}, path, DocumentationResolution::Deferred, *kept.tree)
            | fn::transform(wrapContext)
            | fn::transform_error(describeProcessError);
    };

    auto const read = [&] {
        core::profile::Timer const timer("read");
        return util::readFileContents(path);
    };

    return read() | fn::transform_error(describeReadError) | fn::and_then(parseSource);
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
        using Result = std::expected<std::optional<Context>, std::string>;
        std::vector<Result> results(files.size());
        std::vector<ProcessedFile> kept(files.size());
        {
            core::profile::Timer const timer("files (wall)");
            core::parallelFor(files.size(), [&](std::size_t index) {
                results[index] = processSourceFile(files[index], options, kept[index]);
            });
        }

        std::vector<Context> contexts;
        contexts.reserve(files.size());
        std::optional<std::string> firstError;
        for (auto& result : results) {
            if (!result) {
                spdlog::warn(kTextFormat, result.error());
                if (not firstError.has_value())
                    firstError = std::move(result).error();
            } else if (*result) {
                contexts.push_back(std::move(**result));
            }
        }

        if (firstError.has_value())
            return std::unexpected(std::move(*firstError));

        if (contexts.empty())
            return std::unexpected(kNoContextsError);

        core::profile::Timer const timer("merge (wall, with docs)");
        auto keptFiles = std::move(kept);
        std::erase_if(keptFiles, [](ProcessedFile const& file) { return file.tree == nullptr; });
        auto toProcessed = [&](Context&& context) {
            return ProcessedSources{.context = std::move(context), .files = std::move(keptFiles)};
        };
        return ContextMerger::merge(
                   std::move(contexts),
                   DistributeGroupDocs{options.distributeGroupDocs},
                   ResolveDocs{options.resolveDocumentation}
               )
            | fn::transform(toProcessed);
    } catch (std::exception const& e) {
        return std::unexpected(e.what());
    }
}

}  // namespace vibe::parse
