#include "parse/source_processing.hpp"

#include "context/context_merger.hpp"
#include "context/documentation_resolver.hpp"
#include "core/execution.hpp"
#include "core/profile.hpp"
#include "core/types.hpp"
#include "core/warnings.hpp"
#include "parse/scanner.hpp"
#include "util/file_io.hpp"
#include "util/markdown.hpp"
#include "util/monadic_pipe.hpp"
#include "util/treesitter.hpp"
#include "util/treesitter_node.hpp"

#include <fn/and_then.hpp>
#include <fn/transform.hpp>
#include <fn/transform_error.hpp>
#include <spdlog/spdlog.h>

#include <algorithm>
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
constexpr auto kEmptyExtractSourceError = "Cannot extract context from empty source string";
constexpr auto kExtractContextError = "Error extracting context: {}";
constexpr auto kUnknownExtractContextError = "Unknown error extracting context";
constexpr auto kReadFileError = "Error reading file '{}': {}";
constexpr auto kSkippingEmptySourceLog = "Skipping empty source file: {}";
constexpr auto kProcessFileError = "Error processing file '{}': {}";
constexpr auto kNoSourceFilesError = "No source files provided";
constexpr auto kTextFormat = "{}";
constexpr auto kNoContextsError = "No valid contexts extracted from provided files";

Context
extractMarkdownContext(
    SourceText source,
    std::filesystem::path const& path,
    SourcePosition end,
    std::filesystem::path const& markdownRoot
)
{
    static constexpr auto kMd = "md_";

    auto const base = markdownRoot.empty() ? std::filesystem::current_path() : markdownRoot;
    auto relative = path.is_absolute() ? path.lexically_relative(base) : path;
    if (relative.empty())
        relative = path;

    std::string id = kMd;
    for (unsigned char ch : relative.lexically_normal().generic_string()) {
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9')) {
            id += static_cast<char>(ch);
        } else {
            id += std::format("_{:02x}", ch);
        }
    }

    auto const file = SourceRange{.file = path, .end = end};
    auto page = AuthoredPage{
        .id = std::move(id),
        .title = path.stem().string(),
        .location = {.file = path},
        .doc = {.location = file},
        .isMarkdown = true,
    };
    auto const& text = source.value_of();
    std::vector<std::size_t> lineStarts{0};
    for (auto newline = text.find('\n'); newline != std::string::npos; newline = text.find('\n', newline + 1))
        lineStarts.push_back(newline + 1);

    auto position = [&](std::size_t line, std::size_t column) {
        line = std::clamp(line, 1uz, lineStarts.size());
        auto const start = lineStarts[line - 1];
        return SourcePosition{
            .byte = std::min(start + column - 1, text.size()),
            .line = line,
            .column = column,
        };
    };
    auto const range = [&](util::MarkdownSpan const& span) {
        return SourceRange{
            .file = path,
            .start = position(span.line, std::max(span.column, 1uz)),
            .end = position(span.endLine, span.endColumn + 1),
        };
    };
    auto contents = util::inspectMarkdown(text);
    if (auto& heading = contents.title; heading.has_value() && !heading->text.empty()) {
        page.title = std::move(heading->text);
        page.titleFromHeading = true;
        page.location = range(heading->span);
    }

    for (auto& image : contents.images)
        page.images.push_back({.url = std::move(image.url), .location = range(image.span)});

    page.doc.description = std::move(source).value_of();
    page.doc.locations.description = file;

    Context context;
    context.pages.push_back(std::move(page));
    context.files.push_back({.locations = {file}, .name = path.string()});

    return context;
}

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

static std::expected<Context, std::string>
extractContextImpl(
    SourceText source,
    std::filesystem::path const& path,
    DocumentationResolution resolution,
    ts::Tree const* tree,
    std::filesystem::path const& markdownRoot = {}
)
{
    static constexpr auto kMarkdownExtension = ".md";
    static constexpr auto kMarkdown = ".markdown";

    if (source.value_of().empty())
        return std::unexpected(kEmptyExtractSourceError);

    try {
        SourcePosition end;
        if (!path.empty()) {
            auto const& text = source.value_of();
            end.byte = text.size();
            end.line += static_cast<std::size_t>(std::ranges::count(text, '\n'));
            auto const lastLine = text.rfind('\n');
            end.column += lastLine == std::string::npos ? text.size() : text.size() - lastLine - 1;
        }

        if (path.extension() == kMarkdownExtension || path.extension() == kMarkdown)
            return extractMarkdownContext(std::move(source), path, end, markdownRoot);

        auto assignSourceFile = [&](Context&& context) {
            if (path.empty()) {
                // Text without a path is not a scanned file, so its includes have no file to belong to.
                context.files.clear();
                if (resolution == DocumentationResolution::Immediate)
                    resolveDocumentation(context);

                return std::move(context);
            }

            auto setDocumentFile = [&](Document& doc) {
                for (auto* location : {&doc.location, &doc.locations.brief, &doc.locations.description}) {
                    if (*location)
                        (*location)->file = path;
                }

                for (auto* parameters : {&doc.locations.params, &doc.locations.templateParams}) {
                    for (auto& [name, location] : *parameters)
                        location.file = path;
                }

                for (auto& location : doc.locations.examples)
                    location.file = path;

                for (auto& block : doc.codeBlocks)
                    block.location.file = path;

                for (auto& tag : doc.tags)
                    tag.location.file = path;

                for (auto& image : doc.images)
                    image.location.file = path;

                for (auto& include : doc.includedCode)
                    include.location.file = path;

                for (auto& copy : doc.copyDirectives)
                    copy.location.file = path;

                for (auto* references : {&doc.briefReferences, &doc.descriptionReferences, &doc.seeAlso}) {
                    for (auto& reference : *references)
                        reference.location.file = path;
                }

                for (auto* anchors : {&doc.briefAnchors, &doc.descriptionAnchors}) {
                    for (auto& anchor : *anchors)
                        anchor.location.file = path;
                }
            };
            auto setFile = [&](auto& entities) {
                for (auto& entity : entities) {
                    for (auto& location : entity.locations)
                        location.file = path;

                    if (entity.doc.has_value())
                        setDocumentFile(*entity.doc);
                }
            };
            for (auto& [name, location] : context.namedTypes)
                location.file = path;

            for (auto& binding : context.scopeBindings)
                binding.location.file = path;

            setFile(context.namespaces);
            setFile(context.classes);
            setFile(context.structs);
            setFile(context.unions);
            auto const setRecordFile = [&](auto& records) {
                for (auto& record : records) {
                    for (auto& base : record.record.bases)
                        base.location.file = path;

                    for (auto& relationship : record.record.friends) {
                        relationship.location.file = path;
                        if (relationship.doc.has_value())
                            setDocumentFile(*relationship.doc);
                    }
                }
            };
            setRecordFile(context.classes);
            setRecordFile(context.structs);
            setRecordFile(context.unions);
            setFile(context.concepts);
            setFile(context.enums);
            setFile(context.typeAliases);
            setFile(context.variables);
            for (auto& variable : context.variables) {
                if (variable.anonymousUnion.has_value())
                    variable.anonymousUnion->file = path;
            }

            setFile(context.macros);
            setFile(context.modules);
            for (auto& unit : context.modules) {
                if (unit.globalFragment.has_value())
                    unit.globalFragment->file = path;

                if (unit.privateFragment.has_value())
                    unit.privateFragment->file = path;

                for (auto& import : unit.imports)
                    import.location.file = path;

                for (auto& declaration : unit.exports)
                    declaration.location.file = path;
            }

            for (auto& import : context.imports)
                import.location.file = path;

            for (auto& construct : context.compileTimeConstructs)
                construct.location.file = path;

            for (auto& definition : context.enums)
                setFile(definition.enumerators);

            for (auto& definition : context.concepts)
                definition.constraintLocation.file = path;

            auto const setCallableFile = [&](auto& callables) {
                setFile(callables);
                for (auto& callable : callables) {
                    if (callable.memberGroupLocation.has_value())
                        callable.memberGroupLocation->file = path;
                }
            };
            setCallableFile(context.functions);
            setCallableFile(context.memberFunctions);
            for (auto& page : context.pages) {
                page.location.file = path;
                setDocumentFile(page.doc);
                for (auto& anchor : page.anchors)
                    anchor.location.file = path;
            }

            for (auto& comment : context.comments) {
                comment.location.file = path;
                if (comment.ownerLocation.has_value())
                    comment.ownerLocation->file = path;

                if (comment.explicitDocumentation.has_value() && comment.explicitDocumentation->doc.has_value())
                    setDocumentFile(*comment.explicitDocumentation->doc);
            }

            if (context.files.empty())
                context.files.emplace_back();

            auto& file = context.files.front();
            file.locations = {{.file = path, .end = end}};
            file.name = path.string();
            for (auto& include : file.includes)
                include.location.file = path;

            if (resolution == DocumentationResolution::Immediate)
                resolveDocumentation(context);

            return std::move(context);
        };
        auto scanner = Scanner(std::move(source), path);
        auto scanned = tree != nullptr
            ? scanner.scan(*tree, DocumentationResolution::Deferred)
            : scanner.scan(DocumentationResolution::Deferred);
        return std::move(scanned) | fn::transform(assignSourceFile);
    } catch (std::exception const& e) {
        return std::unexpected(std::format(kExtractContextError, e.what()));
    } catch (...) {
        return std::unexpected(kUnknownExtractContextError);
    }
}

std::expected<Context, std::string>
extractContext(SourceText source, std::filesystem::path const& path, DocumentationResolution resolution)
{
    return extractContextImpl(std::move(source), path, resolution, nullptr);
}

std::expected<Context, std::string>
extractContext(
    SourceText source,
    std::filesystem::path const& path,
    DocumentationResolution resolution,
    ts::Tree const& tree
)
{
    return extractContextImpl(std::move(source), path, resolution, &tree);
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
        auto const isMarkdown = path.extension() == ".md" || path.extension() == ".markdown";
        if (!options.keepTree || isMarkdown || !options.keepTree(path)) {
            return extractContextImpl(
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
