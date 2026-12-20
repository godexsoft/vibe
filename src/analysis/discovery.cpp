#include "analysis/discovery.hpp"

#include "analysis/compilation_database.hpp"
#include "core/types.hpp"
#include "util/file_io.hpp"
#include "util/ranges.hpp"

#include <algorithm>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <optional>
#include <ranges>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace vibe::analysis {

namespace ranges = vibe::util::ranges;
namespace {

constexpr auto kParentDirectory = "..";
constexpr auto kIncludeDirectory = "include";
constexpr auto kSourceDirectory = "src";
constexpr auto kIncludeFlag = "-I";
constexpr auto kSystemIncludeFlag = "-isystem";
constexpr auto kQuote = "\"";

bool
isSourceFile(std::filesystem::path const& path)
{
    static constexpr std::string_view extensions[] = {".h", ".hh", ".hpp", ".hxx", ".ipp", ".cpp", ".cc", ".cxx"};
    auto const ext = path.extension().string();

    return std::ranges::find(extensions, ext) != std::end(extensions);
}

bool
isInside(std::filesystem::path const& path, std::filesystem::path const& root)
{
    auto const relative = path.lexically_relative(root);
    return !relative.empty() && *relative.begin() != kParentDirectory;
}

std::vector<std::filesystem::path>
includeRoots(std::filesystem::path const& root)
{
    std::vector<std::filesystem::path> result{root / kIncludeDirectory, root / kSourceDirectory, root};
    auto const commands = findCompilationDatabase(root);
    if (!std::filesystem::exists(commands))
        return result;

    std::vector<CompileCommand> database;
    try {
        database = loadCompilationDatabase(commands);
    } catch (std::exception const&) {
        return result;
    }

    for (auto const& entry : database) {
        auto const& directory = entry.directory;
        auto const& args = entry.arguments;

        for (std::size_t i = 0; i < args.size(); ++i) {
            std::string path;
            if ((args[i] == kIncludeFlag || args[i] == kSystemIncludeFlag) && i + 1 < args.size()) {
                path = args[++i];
            } else if (args[i].starts_with(kIncludeFlag) && args[i].size() > 2) {
                path = args[i].substr(2);
            }

            if (path.empty())
                continue;

            auto candidate = std::filesystem::path(path);
            if (candidate.is_relative())
                candidate = directory / candidate;

            candidate = candidate.lexically_normal();
            if (isInside(candidate, root))
                result.push_back(std::move(candidate));
        }
    }

    std::ranges::sort(result);
    result.erase(std::ranges::unique(result).begin(), result.end());

    return result;
}

std::vector<SourceFile>
allSources(std::filesystem::path const& root)
{
    std::vector<SourceFile> files;
    for (auto const& top : {root / kSourceDirectory, root / kIncludeDirectory}) {
        std::error_code error;
        if (!std::filesystem::is_directory(top, error))
            continue;

        for (std::filesystem::recursive_directory_iterator it(top, error), end; it != end && !error;
             it.increment(error)) {
            if (it->is_regular_file(error) && isSourceFile(it->path()))
                files.emplace_back(it->path().lexically_normal());
        }
    }

    return files;
}

}  // namespace

std::vector<SourceFile>
discoverIncludes(std::vector<SourceFile> const& targets, std::filesystem::path const& rootPath)
{
    auto const root = std::filesystem::absolute(rootPath).lexically_normal();
    auto const roots = includeRoots(root);
    std::set<std::filesystem::path> seen;
    std::vector<std::filesystem::path> pending;
    for (auto const& target : targets) {
        auto const path = target.value_of();
        pending.push_back((path.is_absolute() ? path : root / path).lexically_normal());
    }

    static std::regex const kInclude(R"(^\s*#\s*include\s*(["<])([^">]+)[">])");
    bool unresolved = false;
    while (!pending.empty() && !unresolved) {
        auto const path = pending.back();
        pending.pop_back();
        if (!seen.insert(path).second)
            continue;

        auto contents = util::readFileContents(path);
        if (not contents.has_value()) {
            unresolved = true;
            break;
        }

        std::istringstream lines(*contents);
        for (std::string line; std::getline(lines, line);) {
            std::smatch match;
            if (!std::regex_search(line, match, kInclude))
                continue;

            auto const name = std::filesystem::path(match[2].str());
            std::vector<std::filesystem::path> candidates;
            if (match[1] == kQuote)
                candidates.push_back(path.parent_path() / name);

            candidates.append_range(
                roots | std::views::transform([&](std::filesystem::path const& directory) { return directory / name; })
            );

            auto const existing = [&](std::filesystem::path const& candidate) -> std::optional<std::filesystem::path> {
                auto normal = candidate.lexically_normal();
                std::error_code error;
                if (isInside(normal, root) && std::filesystem::is_regular_file(normal, error))
                    return normal;

                return std::nullopt;
            };
            if (auto found = candidates | ranges::filterMap(existing) | ranges::first) {
                pending.push_back(std::move(*found));
            } else if (match[1] == kQuote) {
                unresolved = true;
                break;
            }
        }
    }

    if (unresolved) {
        auto files = allSources(root);
        files.append_range(
            targets | std::views::transform([](SourceFile const& target) { return SourceFile(target.value_of()); })
        );
        return files;
    }

    return seen
        | std::views::transform([](std::filesystem::path const& path) { return SourceFile(path); })
        | std::ranges::to<std::vector>();
}

}  // namespace vibe::analysis
