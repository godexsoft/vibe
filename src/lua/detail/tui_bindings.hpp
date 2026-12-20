#pragma once

#include <sol/forward.hpp>

namespace vibe::lua::detail {

/**
 * @brief Creates the `vibe.tui` table: element constructors, `render`, `run`, and `quit`.
 *
 * Elements are plain Lua tables with a `kind`, so views are data a spell can build and inspect.
 * They become FTXUI elements only when drawn.
 *
 * @param lua The Lua state that receives the table
 * @return The `vibe.tui` table
 */
sol::table
createTuiTable(sol::state_view lua);

}  // namespace vibe::lua::detail
