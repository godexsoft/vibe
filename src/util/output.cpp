#include "util/output.hpp"

#include "util/detail/output_controller.hpp"

#include <spdlog/common.h>
#include <spdlog/details/log_msg.h>
#include <spdlog/logger.h>
#include <spdlog/sinks/callback_sink.h>
#include <spdlog/spdlog.h>
#include <unistd.h>

#include <cstdlib>
#include <expected>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace vibe::output {
namespace {

/**
 * @brief Shows a log record as a message, with spdlog's level spelled as Vibe's message levels.
 */
void
showLogRecord(spdlog::details::log_msg const& record)
{
    static constexpr auto kInfo = "info";
    static constexpr auto kWarn = "warn";
    static constexpr auto kError = "error";
    static constexpr auto kFatal = "fatal";
    static constexpr auto kDebug = "debug";

    std::string_view level = kInfo;
    if (record.level == spdlog::level::warn) {
        level = kWarn;
    } else if (record.level == spdlog::level::err) {
        level = kError;
    } else if (record.level >= spdlog::level::critical) {
        level = kFatal;
    } else if (record.level == spdlog::level::debug) {
        level = kDebug;
    }

    detail::Controller::getInstance()
        .message(MessageLevel{level}, MessageText{std::string_view(record.payload.data(), record.payload.size())});
}

}  // namespace

void
installLogger()
{
    static constexpr auto kVibe = "vibe";

    auto logger =
        std::make_shared<spdlog::logger>(kVibe, std::make_shared<spdlog::sinks::callback_sink_mt>(showLogRecord));
    spdlog::set_default_logger(std::move(logger));
}

std::expected<void, OutputError>
setLogFile(std::string const& path)
{
    return detail::Controller::getInstance().setLogFile(path);
}
void
status(StatusSection section, StatusText text)
{
    detail::Controller::getInstance().status(section, text);
}
void
message(MessageLevel level, MessageText text)
{
    detail::Controller::getInstance().message(level, text);
}
void
print(std::string_view text)
{
    detail::Controller::getInstance().print(text);
}

void
suspend()
{
    detail::Controller::getInstance().suspend();
}

void
resume()
{
    detail::Controller::getInstance().resume();
}

bool
isInteractive()
{
    return isatty(STDIN_FILENO) != 0 && isatty(STDOUT_FILENO) != 0;
}

bool
isPrintedOnTerminal()
{
    return isatty(STDOUT_FILENO) != 0;
}

bool
isColorDisabled()
{
    static constexpr auto kNoColorEnvironmentVariable = "NO_COLOR";

    auto const* noColor = std::getenv(kNoColorEnvironmentVariable);

    return noColor != nullptr && *noColor != '\0';
}

void
finish()
{
    detail::Controller::getInstance().finish();
}

}  // namespace vibe::output
