#pragma once

#include <strong_type/equality_with.hpp>
#include <strong_type/implicitly_convertible_to.hpp>
#include <strong_type/type.hpp>

#include <string>

namespace vibe::util {

/**
 * @brief A regular expression that selects source files by path.
 */
using PatternString = strong::type<
    std::string,
    struct pattern_string_t,
    strong::equality_with<std::string>,
    strong::implicitly_convertible_to<std::string>>;

}  // namespace vibe::util
