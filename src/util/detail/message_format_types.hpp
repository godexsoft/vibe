#pragma once

#include <string_view>

namespace vibe::output::detail {

/**
 * @brief How one message level looks on a terminal.
 */
struct LevelStyle {
    /**
     * @brief The level name, as spelled in plain output.
     */
    std::string_view level;

    /**
     * @brief The symbol shown in the badge.
     */
    std::string_view symbol;

    /**
     * @brief The escape sequence for the badge; a background color covers its padding too.
     */
    std::string_view badge;

    /**
     * @brief The escape sequence for the text, or empty for the terminal's default.
     */
    std::string_view text;
};

}  // namespace vibe::output::detail
