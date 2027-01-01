#pragma once

#include "core/types.hpp"
#include "util/monadic_pipe.hpp"  // IWYU pragma: keep
#include "util/pattern_string.hpp"

#include <fn/transform.hpp>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <concepts>
#include <exception>
#include <expected>
#include <filesystem>
#include <format>
#include <ranges>
#include <regex>
#include <set>
#include <string>
#include <utility>
#include <vector>

/**
 * @brief Internal file discovery implementation.
 *
 * Defines the filesystem reader and pattern-matching implementation behind source discovery.
 */
namespace vibe::util::detail {

inline constexpr auto kNoDirectoriesError = "No start directories provided for file discovery.";
inline constexpr auto kNoPatternsError = "No patterns provided for file discovery.";
inline constexpr auto kInvalidRegexError = "Invalid regex pattern provided: ";
inline constexpr auto kScanningDirectoryLog = "Scanning directory: {}";
inline constexpr auto kMatchedFileLog = "Matched file: {}";
inline constexpr auto kErrorSeparator = "; ";
inline constexpr auto kDirectoryErrorFormat = "Directory '{}': {}";
inline constexpr auto kDiscoveredFilesLog = "Discovered {} unique files matching patterns.";

template <typename T>
concept SomeFSReader = requires(T t, std::filesystem::path const& p) {
    { t.findFilesRecursively(p) } -> std::same_as<std::expected<std::vector<SourceFile>, std::string>>;
};

/**
 * @brief Lists the regular files under a directory on the real filesystem.
 */
struct DefaultFSReader {
    [[nodiscard]] static std::expected<std::vector<SourceFile>, std::string>
    findFilesRecursively(std::filesystem::path const& dir);
};

/**
 * @brief File discovery by name pattern; the filesystem reader is a parameter so tests can substitute one.
 */
template <SomeFSReader FSReaderType>
class FilePatternBase {
public:
    /**
     * @brief Discovers files matching any of the given patterns within any of the specified directories.
     *
     * @param startDirs A vector of directory paths to search within recursively.
     * @param patterns A vector of regex patterns (as PatternString) to match filenames against.
     * @param fsReader An object conforming to the SomeFSReader concept for finding files.
     * @return An expected containing a vector of unique SourceFile objects matching the criteria,
     *         or a string error message.
     */
    static std::expected<std::vector<SourceFile>, std::string>
    discover(
        std::vector<std::filesystem::path> const& startDirs,
        std::vector<PatternString> const& patterns,
        FSReaderType const& fsReader = FSReaderType{}
    )
    {
        namespace rg = std::ranges;
        namespace vs = std::ranges::views;

        if (startDirs.empty())
            return std::unexpected(kNoDirectoriesError);

        if (patterns.empty())
            return std::unexpected(kNoPatternsError);

        std::vector<std::regex> compiledPatterns;
        try {
            compiledPatterns = patterns                                             //
                | vs::transform([](auto&& v) { return std::regex(v.value_of()); })  //
                | rg::to<std::vector>();
        } catch (std::regex_error const& e) {
            return std::unexpected(kInvalidRegexError + std::string(e.what()));
        }

        std::set<std::filesystem::path> uniqueFiles;  // Use set for automatic uniqueness and sorting
        std::string accumulatedErrors;

        for (auto const& dir : startDirs) {
            auto matches = [&] -> std::expected<void, std::string> {
                try {
                    spdlog::debug(kScanningDirectoryLog, dir.string());
                    auto addMatches = [&](auto const& files) {
                        // filter_view::begin is not const.
                        // NOLINTNEXTLINE(misc-const-correctness)
                        auto matchingFiles = files | vs::filter([&](SourceFile const& file) {
                                                 auto path = file.value_of().string();

                                                 return rg::any_of(compiledPatterns, [&](auto const& pattern) {
                                                     return std::regex_match(path, pattern);
                                                 });
                                             });
                        for (auto const& file : matchingFiles) {
                            uniqueFiles.insert(std::filesystem::absolute(file.value_of()));
                            spdlog::debug(kMatchedFileLog, file.value_of().string());
                        }
                    };
                    return fsReader.findFilesRecursively(dir) | fn::transform(addMatches);
                } catch (std::exception const& error) {
                    return std::unexpected(error.what());
                }
            }();
            if (not matches.has_value()) {
                auto error = matches.error();
                if (error.find(dir.string()) == std::string::npos)
                    error = std::format(kDirectoryErrorFormat, dir.string(), error);

                if (!accumulatedErrors.empty())
                    accumulatedErrors += kErrorSeparator;

                accumulatedErrors += error;
            }
        }

        if (!accumulatedErrors.empty()) {
            // One unreadable directory fails the whole discovery rather than returning partial results.
            return std::unexpected(accumulatedErrors);
        }

        auto results = std::move(uniqueFiles)                                                            //
            | vs::transform([](auto&& f) { return SourceFile(std::forward<decltype(f)>(f).string()); })  //
            | rg::to<std::vector>();

        spdlog::debug(kDiscoveredFilesLog, results.size());

        return results;
    }

    static std::expected<std::vector<SourceFile>, std::string>
    discover(
        std::filesystem::path const& startDir,
        PatternString const& pattern,
        FSReaderType const& fsReader = FSReaderType{}
    )
    {
        return discover(std::vector{startDir}, std::vector{pattern}, fsReader);
    }
};

using FilePattern = FilePatternBase<DefaultFSReader>;

}  // namespace vibe::util::detail
