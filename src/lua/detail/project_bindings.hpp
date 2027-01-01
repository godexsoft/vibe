#pragma once

#include "lua/lua_types.hpp"

#include <sol/forward.hpp>
#include <sol/optional.hpp>
#include <sol/table.hpp>

#include <string>

namespace vibe::lua::detail {

/**
 * @brief Registers the Project, Type, and Flow usertypes.
 *
 * @param lua The Lua state
 */
void
registerProjectTypes(sol::state_view lua);

/**
 * @brief `vibe.project(files, options)`: scans files and returns a Project.
 *
 * Options: `documentation` (resolve documentation, default true), `distributeGroupDocs`, `markdownRoot`, `root` (the
 * project whose relics are used; the current directory unless named, and none when empty), and `trees` (true, or a list
 * of files whose syntax trees are kept from the scan).
 *
 * @param state The Lua state
 * @param files The files to scan
 * @param options The options table, or nil
 * @return A Result holding the Project, or the first failure
 */
LuaResult
openProject(sol::this_state state, sol::table const& files, sol::optional<sol::table> options);

/**
 * @brief `vibe.context.process(files, distributeGroupDocs)`: the merged context as a Lua table.
 *
 * @param state The Lua state
 * @param files The files to scan
 * @param distributeGroupDocs Whether to share group documentation
 * @return A Result holding the context table
 */
LuaResult
processSourcesTable(sol::this_state state, sol::table const& files, sol::optional<bool> distributeGroupDocs);

/**
 * @brief `vibe.cpp.parseType(text)`: a Type parsed from its spelling, or nil.
 *
 * @param state The Lua state
 * @param text The type's spelling
 * @return The Type, or nil
 */
sol::object
parseTypeText(sol::this_state state, std::string const& text);

}  // namespace vibe::lua::detail
