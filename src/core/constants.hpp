#pragma once

#include <string_view>

/**
 * @brief Constants shared across parsing and context resolution.
 */
namespace vibe::constants {

/**
 * @brief The separator between components of a qualified name.
 */
inline constexpr std::string_view kNamespaceDelimiter = "::";

}  // namespace vibe::constants
