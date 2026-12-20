#pragma once

#include "app/app_error.hpp"
#include "app/command_line.hpp"
#include "lua/lua_script_runner.hpp"

#include <expected>

namespace vibe::app {

/**
 * @brief Runs `vibe cast`: finds the spell and runs it with its arguments.
 *
 * A spell name is looked up from the command's root, nearest directory first. The runner reports a
 * spell's own errors as they happen.
 *
 * @param command The parsed cast command
 * @return How the spell completed, or why it could not be found or failed
 */
std::expected<lua::ScriptOutcome, AppError>
execute(CastCommand const& command);

}  // namespace vibe::app
