#pragma once

#include "app/app_error.hpp"
#include "app/command_line.hpp"
#include "lua/lua_script_runner.hpp"

#include <expected>

/**
 * @brief The steps of a `vibe` run, chained in `main`: parse, configure concurrency and output, run, report.
 * @ingroup vibe_app
 */
namespace vibe::app {

/**
 * @brief Sizes the shared thread pool from `-j` or `--parallel`; without them the default size stays.
 *
 * It runs before anything uses the pool, which is created on first use.
 *
 * @param commandLine The parsed command line
 * @return The same command line, or why the size cannot be used
 */
std::expected<CommandLine, AppError>
configureConcurrency(CommandLine commandLine);

/**
 * @brief Applies the output options: the log file and the message verbosity.
 *
 * @param commandLine The parsed command line
 * @return The same command line, or why the log file could not be opened
 */
std::expected<CommandLine, AppError>
configureOutput(CommandLine commandLine);

/**
 * @brief Runs the parsed command.
 *
 * @param commandLine The parsed command line
 * @return How the command completed, or why it failed
 */
std::expected<lua::ScriptOutcome, AppError>
runCommand(CommandLine const& commandLine);

/**
 * @brief Reports a failure as an error message and keeps it as the result.
 *
 * @param error The failure to report
 * @return The failure
 */
std::expected<lua::ScriptOutcome, AppError>
reportFailure(AppError error);

/**
 * @brief The process exit code for a run: 0 when passed, 1 when the spell returned false, 2 on error.
 *
 * @param outcome How the run completed
 * @return 0, 1, or 2
 */
int
exitCode(std::expected<lua::ScriptOutcome, AppError> const& outcome);

}  // namespace vibe::app
