#pragma once

#include "core/string_view_type.hpp"

#include <strong_type/equality.hpp>
#include <strong_type/implicitly_convertible_to.hpp>
#include <strong_type/ostreamable.hpp>
#include <strong_type/type.hpp>

#include <expected>
#include <string>
#include <string_view>

/**
 * @brief Terminal and log file output shared by native diagnostics and Lua spells.
 *
 * Status updates replace a transient progress line on a terminal; messages are kept. Status and messages go
 * to stderr, or to a log file when one is set. A command's own results, such as a listing, go to stdout.
 */
namespace vibe::output {

/**
 * @brief Why output could not be set up, as the message shown to the user.
 */
using OutputError = strong::type<std::string, struct output_error_t, strong::equality, strong::ostreamable>;

/**
 * @brief A short label for the current stage, shown before the status details.
 */
using StatusSection =
    core::StringViewType<struct status_section_t, strong::implicitly_convertible_to<std::string_view>>;

/**
 * @brief Details of the current step, shown after the status section.
 */
using StatusText = core::StringViewType<struct status_text_t, strong::implicitly_convertible_to<std::string_view>>;

/**
 * @brief The level of a message, such as `info`, `warn`, or `error`.
 */
using MessageLevel = core::StringViewType<struct message_level_t, strong::implicitly_convertible_to<std::string_view>>;

/**
 * @brief The text of a message.
 */
using MessageText = core::StringViewType<struct message_text_t, strong::implicitly_convertible_to<std::string_view>>;

/**
 * @brief Routes spdlog through this output. Install it before argument parsing so every diagnostic shares the stream.
 */
void
installLogger();

/**
 * @brief Appends all status and messages to a file instead of stderr.
 *
 * @param path The log file to open for appending
 * @return Nothing on success, or why the file could not be opened
 */
std::expected<void, OutputError>
setLogFile(std::string const& path);

/**
 * @brief Replaces the current transient progress status.
 *
 * @param section A short label for the current stage
 * @param text Details of the current step
 */
void
status(StatusSection section, StatusText text);

/**
 * @brief Writes a message that stays visible, above any progress status.
 *
 * @param level `info`, `warn`, or `error`
 * @param text The message
 */
void
message(MessageLevel level, MessageText text);

/**
 * @brief Writes a line of command results to stdout, where it can be piped apart from messages.
 *
 * @param text The line, without its newline
 */
void
print(std::string_view text);

/**
 * @brief Hands the terminal to a full-screen interface: stops drawing the status line and holds messages.
 *
 * Messages and results that would reach the terminal are kept, in order, until `resume()`. A log file
 * still receives its messages as they happen.
 */
void
suspend();

/**
 * @brief Takes the terminal back after `suspend()`: writes the held output and drops the old status line.
 *
 * The stage shown before the full-screen interface is over, so its status is not drawn again.
 */
void
resume();

/**
 * @brief Checks whether stdin and stdout are both terminals, so a full-screen interface can run.
 *
 * @return Whether the program can interact with a user
 */
bool
isInteractive();

/**
 * @brief Checks whether results written with `print` are read on a terminal, rather than in a file or another program.
 *
 * @return Whether stdout is a terminal
 */
bool
isPrintedOnTerminal();

/**
 * @brief Checks whether the user asked for output without colors; see https://no-color.org.
 *
 * @return Whether `NO_COLOR` is set
 */
bool
isColorDisabled();

/**
 * @brief Stops the progress animation and clears the transient status line.
 */
void
finish();

}  // namespace vibe::output
