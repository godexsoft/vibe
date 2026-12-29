#include "context/detail/documentation_file_index.hpp"

#include "context/detail/include_file_index.hpp"
#include "context/symbol_resolver.hpp"
#include "core/types.hpp"

#include <filesystem>
#include <iterator>
#include <ranges>
#include <string_view>
#include <utility>
#include <vector>

namespace vibe::detail {
namespace {

using includes::detail::normalized;
using symbol_resolution::Resolution;

/**
 * @brief The file name at the end of a path.
 *
 * @param name A path with `/` between components
 * @return The text after the last `/`
 */
std::string_view
lastComponent(std::string_view name)
{
    return name.substr(name.rfind('/') + 1);
}

}  // namespace

DocumentationFileIndex::DocumentationFileIndex(std::vector<FileInfo>& files)
{
    for (auto& file : files) {
        auto const& name = byName_.try_emplace(normalized(file.name), &file).first->first;
        byLastComponent_[lastComponent(name)].emplace_back(name, &file);
    }
}

std::pair<Resolution, FileInfo*>
DocumentationFileIndex::find(
    std::filesystem::path const& target,
    std::filesystem::path const& origin,
    bool allowRelativeSuffix
) const
{
    auto const path = target.empty() ? origin : origin.parent_path() / target;
    if (auto const exact = byName_.find(normalized(path)); exact != byName_.end())
        return {Resolution::Found, exact->second};

    if (target.empty() || target.is_absolute() || (target.has_parent_path() && !allowRelativeSuffix))
        return {Resolution::Missing, nullptr};

    auto const suffix = normalized(target);
    auto const candidates = byLastComponent_.find(lastComponent(suffix));
    if (candidates == byLastComponent_.end())
        return {Resolution::Missing, nullptr};

    auto const isNamed = [&](std::string_view name) {
        return name.ends_with(suffix) && (name.size() == suffix.size() || name[name.size() - suffix.size() - 1] == '/');
    };
    auto owners = candidates->second
        | std::views::filter([&](auto const& candidate) { return isNamed(candidate.first); })
        | std::views::values;
    auto const owner = owners.begin();
    if (owner == owners.end())
        return {Resolution::Missing, nullptr};

    if (std::ranges::next(owner) != owners.end())
        return {Resolution::Ambiguous, nullptr};

    return {Resolution::Found, *owner};
}

}  // namespace vibe::detail
