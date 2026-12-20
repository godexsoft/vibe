#include "util/file_pattern.hpp"

#include "core/types.hpp"
#include "util/detail/file_pattern.hpp"
#include "util/pattern_string.hpp"

#include <exception>
#include <filesystem>
#include <format>
#include <ranges>
#include <string>
#include <vector>

namespace vibe::util::detail {
namespace {

constexpr auto kMissingDirectoryError = "Directory '{}' does not exist.";
constexpr auto kNotDirectoryError = "'{}' is not a directory.";

}  // namespace

std::expected<std::vector<SourceFile>, std::string>
DefaultFSReader::findFilesRecursively(std::filesystem::path const& dir)
{
    namespace fs = std::filesystem;
    try {
        if (!fs::exists(dir))
            return std::unexpected(std::format(kMissingDirectoryError, dir.string()));

        if (!fs::is_directory(dir))
            return std::unexpected(std::format(kNotDirectoryError, dir.string()));

        return fs::recursive_directory_iterator(dir)
            | std::views::filter([](fs::directory_entry const& entry) { return entry.is_regular_file(); })
            | std::views::transform([](fs::directory_entry const& entry) { return SourceFile{entry.path()}; })
            | std::ranges::to<std::vector>();
    } catch (std::exception const& error) {
        return std::unexpected(error.what());
    }
}

}  // namespace vibe::util::detail

namespace vibe::util {
namespace {

constexpr auto kMissingDirectoriesError = "No start directories provided";
constexpr auto kMissingPatternsError = "No patterns provided";

}  // namespace

std::expected<std::vector<SourceFile>, std::string>
findAbsoluteSourceFiles(std::vector<DirectoryPath> const& dirs, std::vector<PatternString> const& patterns)
{
    if (dirs.empty())
        return std::unexpected(kMissingDirectoriesError);

    if (patterns.empty())
        return std::unexpected(kMissingPatternsError);

    auto const paths = dirs
        | std::views::transform([](DirectoryPath const& dir) { return dir.value_of(); })
        | std::ranges::to<std::vector>();

    return detail::FilePattern::discover(paths, patterns);
}

}  // namespace vibe::util
