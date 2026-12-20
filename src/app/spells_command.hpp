#pragma once

#include "app/app_error.hpp"
#include "app/command_line.hpp"
#include "lua/lua_script_runner.hpp"

#include <expected>

namespace vibe::app {

/**
 * @brief Runs `vibe spells`: prints each spell a cast can name, with its file and summary.
 *
 * Each line shows the spell a name runs; indented lines name the farther files it hides.
 *
 * @param command The parsed spells command
 * @return Success; listing cannot fail
 */
std::expected<lua::ScriptOutcome, AppError>
execute(SpellsCommand const& command);

}  // namespace vibe::app
