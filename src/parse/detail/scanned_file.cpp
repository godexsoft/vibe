#include "parse/detail/scanned_file.hpp"

#include "core/profile.hpp"
#include "core/types.hpp"
#include "core/warnings.hpp"
#include "parse/detail/context_extraction.hpp"
#include "parse/source_processing.hpp"
#include "util/file_io.hpp"
#include "util/monadic_pipe.hpp"
#include "util/treesitter.hpp"

#include <fn/transform_error.hpp>

#include <expected>
#include <filesystem>
#include <format>
#include <functional>
#include <memory>
#include <string>
#include <utility>

namespace vibe::parse::detail {
namespace {

constexpr auto kReadFileError = "Error reading file '{}': {}";
constexpr auto kSkippingEmptySourceLog = "Skipping empty source file: {}";
constexpr auto kProcessFileError = "Error processing file '{}': {}";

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
    ScannedFile file{.textHash = std::hash<std::string>{}(source)};
    core::WarningRecorder const recorder(file.warnings);
    if (source.empty()) {
        core::warn(std::format(kSkippingEmptySourceLog, path.string()));
        return file;
    }

    auto const describeError = [&](std::string const& error) {
        return std::format(kProcessFileError, path.string(), error);
    };
    if (isTreeKept(options, path)) {
        core::profile::Timer const timer("parse");
        auto tree = parseCpp(SourceText{source});
        if (!tree.has_value())
            return std::unexpected(describeError(tree.error()));

        file.kept = {
            .path = path,
            .source = source,
            .tree = std::make_shared<ts::Tree const>(std::move(*tree)),
        };
    }

    auto context = extractContext(
        SourceText{std::move(source)},
        path,
        DocumentationResolution::Deferred,
        file.kept.tree.get(),
        options.markdownRoot
    );
    if (!context.has_value())
        return std::unexpected(describeError(context.error()));

    file.context = std::move(*context);

    return file;
}

}  // namespace vibe::parse::detail
