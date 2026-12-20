#pragma once

#include <cstddef>
#include <string_view>
#include <utility>
#include <vector>

namespace vibe::detail {

using ByteRange = std::pair<std::size_t, std::size_t>;

/**
 * @brief A `@cond` or `@endcond` command, with the section label of a `@cond`.
 */
struct ConditionalMarker {
    bool opening{};
    std::string_view label;
};

/**
 * Open `@cond` sections and the byte ranges of the closed sections that are disabled.
 */
struct ConditionalScan {
    std::vector<std::pair<std::size_t, bool>> open;
    std::vector<ByteRange> hidden;
};

}  // namespace vibe::detail
