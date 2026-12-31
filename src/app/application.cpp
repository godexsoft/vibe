#include "app/application.hpp"

#include "app/app_error.hpp"
#include "app/cast_command.hpp"
#include "app/command_line.hpp"
#include "app/relics_command.hpp"
#include "app/spells_command.hpp"
#include "core/execution.hpp"
#include "lua/lua_script_runner.hpp"
#include "util/output.hpp"

#include <spdlog/common.h>
#include <spdlog/spdlog.h>

#include <cstdlib>
#include <expected>
#include <utility>
#include <variant>

namespace vibe::app {
namespace {

/**
 * @brief Runs `vibe --version`.
 */
std::expected<lua::ScriptOutcome, AppError>
execute(VersionCommand const& /*command*/)
{
    output::print(kVersion);
    return lua::ScriptOutcome::Passed;
}

}  // namespace

std::expected<CommandLine, AppError>
configureConcurrency(CommandLine commandLine)
{
    if (commandLine.threads.has_value()) {
        if (auto configured = core::ExecutionContext::configure(*commandLine.threads); not configured.has_value())
            return std::unexpected(AppError{std::move(configured.error()).value_of()});
    }

    return commandLine;
}

std::expected<CommandLine, AppError>
configureOutput(CommandLine commandLine)
{
    if (commandLine.logFile.has_value()) {
        if (auto configured = output::setLogFile(*commandLine.logFile); not configured.has_value())
            return std::unexpected(AppError{std::move(configured.error()).value_of()});
    }

    spdlog::set_level(commandLine.verbose ? spdlog::level::debug : spdlog::level::info);

    return commandLine;
}

std::expected<lua::ScriptOutcome, AppError>
runCommand(CommandLine const& commandLine)
{
    return std::visit([](auto const& command) { return execute(command); }, commandLine.command);
}

std::expected<lua::ScriptOutcome, AppError>
reportFailure(AppError error)
{
    static constexpr auto kError = "error";

    output::message(output::MessageLevel{kError}, output::MessageText{error.value_of()});

    return std::unexpected(std::move(error));
}

int
exitCode(std::expected<lua::ScriptOutcome, AppError> const& outcome)
{
    if (not outcome.has_value())
        return 2;

    return *outcome == lua::ScriptOutcome::Passed ? EXIT_SUCCESS : EXIT_FAILURE;
}

}  // namespace vibe::app
