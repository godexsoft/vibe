#include "context/detail/include_file_index.hpp"

#include "core/types.hpp"
#include "util/ranges.hpp"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <iterator>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

namespace vibe::includes::detail {
namespace {

namespace ranges = vibe::util::ranges;

std::size_t
sharedDirectories(std::string_view first, std::string_view second)
{
    auto const sameSegment = [](auto const& segments) {
        auto const& [lhs, rhs] = segments;
        return std::ranges::equal(lhs, rhs);
    };

    return static_cast<std::size_t>(std::ranges::distance(
        std::views::zip(std::views::split(directoryOf(first), '/'), std::views::split(directoryOf(second), '/'))
        | std::views::take_while(sameSegment)
    ));
}

auto
suffixes(std::string_view path)
{
    auto const startsSegment = [path](auto const at) { return at == 0 ? path.front() != '/' : path[at - 1] == '/'; };

    return std::views::iota(0uz, path.size())
        | std::views::filter(startsSegment)
        | std::views::transform([path](auto const at) { return path.substr(at); });
}

}  // namespace

std::string
normalized(std::filesystem::path const& path)
{
    return path.lexically_normal().generic_string();
}

std::string_view
directoryOf(std::string_view path)
{
    auto const slash = path.rfind('/');
    return slash == std::string_view::npos ? std::string_view{} : path.substr(0, slash);
}

FileIndex::FileIndex(std::vector<FileInfo> const& files)
    : paths_(
          files
          | std::views::transform([](FileInfo const& file) { return normalized(file.name); })
          | std::ranges::to<std::vector>()
      )
{
    for (auto const index : std::views::iota(0uz, paths_.size())) {
        if (!byPath_.try_emplace(paths_[index], index).second)
            continue;

        for (auto const suffix : suffixes(paths_[index]))
            bySuffix_[std::string(suffix)].push_back(index);
    }
}

std::optional<std::size_t>
FileIndex::exact(std::string_view path) const
{
    auto const it = byPath_.find(path);
    return it == byPath_.end() ? std::nullopt : std::optional{it->second};
}

std::optional<std::size_t>
FileIndex::closest(std::string_view suffix, std::string_view includer) const
{
    auto const it = bySuffix_.find(suffix);
    if (it == bySuffix_.end())
        return std::nullopt;

    auto const& candidates = it->second;
    auto const closeness = [&](std::size_t index) { return sharedDirectories(paths_[index], includer); };
    auto const best = std::ranges::max(candidates | std::views::transform(closeness));
    auto const isNearest = [&](std::size_t index) { return closeness(index) == best; };
    if (std::ranges::count_if(candidates, isNearest) != 1)
        return std::nullopt;

    return candidates | std::views::filter(isNearest) | ranges::first;
}

}  // namespace vibe::includes::detail
