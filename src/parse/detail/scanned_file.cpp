#include "parse/detail/scanned_file.hpp"

#include "core/profile.hpp"
#include "core/types.hpp"
#include "core/warnings.hpp"
#include "parse/detail/context_extraction.hpp"
#include "parse/source_processing.hpp"
#include "relic/file_scan.hpp"
#include "util/checksum.hpp"
#include "util/file_io.hpp"
#include "util/monadic_pipe.hpp"
#include "util/treesitter.hpp"

#include <fn/transform.hpp>
#include <fn/transform_error.hpp>

#include <algorithm>
#include <expected>
#include <filesystem>
#include <format>
#include <memory>
#include <string>
#include <utility>

namespace vibe::parse::detail {
namespace {

constexpr auto kReadFileError = "Error reading file '{}': {}";
constexpr auto kSkippingEmptySourceLog = "Skipping empty source file: {}";
constexpr auto kProcessFileError = "Error processing file '{}': {}";

std::string
describeError(std::filesystem::path const& path, std::string const& error)
{
    return std::format(kProcessFileError, path.string(), error);
}

// The text and tree of a file, if the options keep them.
std::expected<ProcessedFile, std::string>
keepTree(std::filesystem::path const& path, std::string const& source, SourceProcessingOptions const& options)
{
    if (!isTreeKept(options, path))
        return ProcessedFile{};

    core::profile::Timer const timer("parse");

    return parseCpp(SourceText{source}) | fn::transform([&](ts::Tree tree) {
               return ProcessedFile{
                   .path = path,
                   .source = source,
                   .tree = std::make_shared<ts::Tree const>(std::move(tree)),
               };
           });
}

}  // namespace

bool
isTreeKept(SourceProcessingOptions const& options, std::filesystem::path const& path)
{
    return options.keepTree && !isMarkdown(path) && options.keepTree(path);
}

std::expected<std::string, std::string>
readSource(std::filesystem::path const& path)
{
    core::profile::Timer const timer("read");

    return util::readFileContents(path) | fn::transform_error([&](std::string const& error) {
               return std::format(kReadFileError, path.string(), error);
           });
}

std::expected<ScannedFile, std::string>
scanFile(std::filesystem::path const& path, std::string source, SourceProcessingOptions const& options)
{
    ScannedFile file{.textHash = util::checksum(source)};
    core::WarningRecorder const recorder(file.warnings);
    if (source.empty()) {
        core::warn(std::format(kSkippingEmptySourceLog, path.string()));
        return file;
    }

    auto kept = keepTree(path, source, options);
    if (!kept.has_value())
        return std::unexpected(describeError(path, kept.error()));

    file.kept = std::move(*kept);
    auto context = extractContext(
        SourceText{std::move(source)},
        path,
        DocumentationResolution::Deferred,
        file.kept.tree.get(),
        options.markdownRoot
    );
    if (!context.has_value())
        return std::unexpected(describeError(path, context.error()));

    file.context = std::move(*context);

    return file;
}

std::expected<ScannedFile, std::string>
restoreFile(
    std::filesystem::path const& path,
    std::string source,
    relic::FileScan known,
    SourceProcessingOptions const& options
)
{
    ScannedFile file{.textHash = util::checksum(source), .warnings = std::move(known.warnings)};
    std::ranges::for_each(file.warnings, core::warn);
    if (!known.context.has_value())
        return file;

    auto kept = keepTree(path, source, options);
    if (!kept.has_value())
        return std::unexpected(describeError(path, kept.error()));

    file.kept = std::move(*kept);
    file.context = std::move(known.context);

    return file;
}

}  // namespace vibe::parse::detail
