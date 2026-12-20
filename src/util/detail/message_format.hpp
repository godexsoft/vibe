#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace vibe::output::detail {

/**
 * @brief How output lines are written.
 */
enum class Decoration {
    /**
     * @brief Plain ASCII, as in `warn: text`, for pipes, log files, and `NO_COLOR`.
     */
    Plain,

    /**
     * @brief A colored severity symbol before the text, for an interactive terminal.
     */
    Terminal,
};

/**
 * @brief Formats a message line.
 *
 * Plain output writes the level, a colon, and the text. Terminal output writes a colored symbol for
 * `debug`, `info`, `warn`, `error`, or `fatal` in a three-column badge, errors on a red background,
 * then the text; continuation lines are indented under the text. Unknown levels are written plain.
 *
 * @param level The message level
 * @param text The message, possibly spanning several lines
 * @param decoration How to write it
 * @return The line to write, without a trailing newline
 */
std::string
formatMessage(std::string_view level, std::string_view text, Decoration decoration);

/**
 * @brief Formats the transient status line drawn on a terminal.
 *
 * Line breaks and tabs in the section and detail become spaces. When the terminal width is known,
 * the section and then the detail are shortened to fit beside the spinner.
 *
 * @param frame The current spinner frame
 * @param section A short label for the current stage
 * @param detail Details of the current step
 * @param columns The terminal width, or 0 when unknown
 * @param decoration Whether to color the line
 * @return The status line, without the leading carriage return or erase sequence
 */
std::string
formatStatus(
    std::string_view frame,
    std::string_view section,
    std::string_view detail,
    std::size_t columns,
    Decoration decoration
);

}  // namespace vibe::output::detail
