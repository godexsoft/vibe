#pragma once

#include <cstddef>
#include <functional>
#include <string_view>

namespace vibe::util {

/**
 * @brief A transparent string hash, so unordered containers keyed by std::string accept std::string_view lookups.
 */
struct StringHash {
    /**
     * @brief Enables heterogeneous lookup.
     */
    using is_transparent = void;

    /**
     * @brief Hashes a string.
     *
     * @param value The string to hash
     * @return The hash of @p value
     */
    std::size_t
    operator()(std::string_view value) const
    {
        return std::hash<std::string_view>{}(value);
    }
};

}  // namespace vibe::util
