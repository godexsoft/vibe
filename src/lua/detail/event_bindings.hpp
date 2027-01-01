#pragma once

#include "lua/lua_types.hpp"

#include <sol/forward.hpp>
#include <sol/table.hpp>

namespace vibe::lua::detail {

/**
 * @brief Registers the Events usertype.
 *
 * @param lua The Lua state
 */
void
registerEventTypes(sol::state_view lua);

/**
 * @brief `vibe.events(options)`: waits for input, file changes, or both.
 *
 * Options: `input` (read standard input), and `paths` with `patterns` (the directories to watch, and
 * the regular expressions for their files).
 *
 * @param state The Lua state
 * @param options The options table
 * @return A Result holding the Events, or why the files cannot be watched
 */
LuaResult
openEvents(sol::this_state state, sol::table const& options);

}  // namespace vibe::lua::detail
