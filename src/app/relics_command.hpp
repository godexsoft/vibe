#pragma once

#include "app/app_error.hpp"
#include "app/command_line.hpp"
#include "lua/lua_script_runner.hpp"

#include <expected>

namespace vibe::app {

/**
 * @brief Lists the relics of the project in the current directory, and whether the next scan can use them.
 *
 * @param command The request
 * @return The command outcome or an error
 */
std::expected<lua::ScriptOutcome, AppError>
execute(RelicsCommand const& command);

/**
 * @brief Removes the relics of the project in the current directory.
 *
 * @param command The request
 * @return The command outcome or an error
 */
std::expected<lua::ScriptOutcome, AppError>
execute(RelicsPurgeCommand const& command);

}  // namespace vibe::app
