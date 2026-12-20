#include "context/include_resolver.hpp"

#include "context/detail/include_file_index.hpp"
#include "core/types.hpp"
#include "util/monadic_pipe.hpp"

#include <fn/or_else.hpp>
#include <fn/transform.hpp>

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace vibe::includes {

void
resolve(std::vector<FileInfo>& files)
{
    detail::FileIndex const index(files);
    auto const nameOf = [&](std::size_t found) { return files[found].name; };
    for (auto& file : files) {
        auto const includer = detail::normalized(file.name);
        for (auto& include : file.includes) {
            auto const written = detail::normalized(include.path);
            auto const sibling = [&] {
                return include.isSystem
                    ? std::nullopt
                    : index.exact(detail::normalized(std::filesystem::path(detail::directoryOf(includer)) / written));
            };
            auto const underIncludeDirectory = [&] {
                return std::filesystem::path(written).is_absolute()
                    ? index.exact(written)
                    : index.closest(written, includer);
            };
            include.resolved = sibling() | fn::or_else(underIncludeDirectory) | fn::transform(nameOf);
        }
    }
}

}  // namespace vibe::includes
