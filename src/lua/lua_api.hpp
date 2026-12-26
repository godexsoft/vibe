#pragma once

#include "lua_types.hpp"
#include "util/file_io.hpp"

#include <sol/forward.hpp>

#include <optional>
#include <string>

/**
 * @brief Bindings and script execution for the Vibe Lua API.
 *
 * Adapts native file discovery, source processing, and rendering operations to Lua arguments and results.
 * @ingroup vibe_lua
 */
namespace vibe::lua {

/**
 * @brief Internal Lua error token used to stop a spell after a fatal diagnostic.
 */
inline constexpr auto kFatalSignal = "\x1eVIBE_FATAL\x1e";

/**
 * @brief Finds files matching specific patterns in the given directories
 *
 * @param state The current Lua state
 * @param dirsTable A Lua table containing directories to search in
 * @param patternsTable A Lua table containing patterns to match files against
 * @return LuaResult containing matched files or error
 * @ingroup vibe_lua
 */
LuaResult
findFiles(sol::this_state state, sol::table const& dirsTable, sol::table const& patternsTable);

/**
 * @brief Reads the content of a file
 *
 * @param state The current Lua state
 * @param filePath Path to the file to read
 * @return LuaResult containing the file content or error
 */
LuaResult
readFile(sol::this_state state, std::string const& filePath);

/**
 * @brief Parses JSON text into Lua values, with one-based tables for arrays.
 *
 * @param state The current Lua state
 * @param source JSON text to parse
 * @return LuaResult containing the parsed value or a parse error
 */
LuaResult
decodeJson(sol::this_state state, std::string const& source);

/**
 * @brief Writes content to a file
 *
 * @param state The current Lua state
 * @param filePath Path to the file to write
 * @param content Content to write to the file
 * @return LuaResult indicating success or error
 */
LuaResult
writeFile(sol::this_state state, util::OutputFile const& filePath, util::FileContents const& content);

/**
 * @brief Parses C++ source code
 *
 * @param state The current Lua state
 * @param sourceString C++ source code as a string
 * @return LuaResult containing the parsed AST or error
 * @ingroup vibe_lua
 */
LuaResult
parseCpp(sol::this_state state, std::string const& sourceString);

/**
 * @brief Extracts context from C++ source text.
 *
 * @param state The current Lua state
 * @param astOrSource Source code string; AST objects are rejected
 * @return LuaResult containing the extracted context or error
 */
LuaResult
extractContext(sol::this_state state, sol::object const& astOrSource);

/**
 * @brief Returns the first context; merging Lua tables is not implemented.
 *
 * @param state The current Lua state
 * @param contextList Candidate contexts; only the first is used
 * @return The first context, or an error when the list is empty or its first entry is not a table
 */
LuaResult
mergeContexts(sol::this_state state, sol::table const& contextList);

/**
 * @brief Renders a template with the given data
 *
 * @param state The current Lua state
 * @param templateString Template string to render
 * @param dataTable Data to use for template rendering
 * @return LuaResult containing the rendered template or error
 * @ingroup vibe_lua
 */
LuaResult
renderTemplate(sol::this_state state, std::string const& templateString, sol::table const& dataTable);

/**
 * @brief Renders a template file with the given data
 *
 * @param state The current Lua state
 * @param templatePath Path to the template file
 * @param dataTable Data to use for template rendering
 * @return LuaResult containing the rendered template or error
 */
LuaResult
renderTemplateFile(sol::this_state state, std::string const& templatePath, sol::table const& dataTable);

/**
 * @brief Processes source files according to configuration
 *
 * @param state The current Lua state
 * @param filesTable A Lua table containing files to process
 * @param distributeGroupDocs Share the first documented member's text with undocumented group members
 * @return LuaResult containing the processing results or error
 * @ingroup vibe_lua
 */
LuaResult
processSources(
    sol::this_state state,
    sol::table const& filesTable,
    std::optional<bool> distributeGroupDocs = std::nullopt
);

/**
 * @brief Opens the standard libraries that spells may use.
 *
 * @param lua The Lua state
 */
void
openSpellLibraries(sol::state& lua);

/**
 * @brief Registers the Vibe API with the Lua state
 *
 * @param lua The Lua state to register the API with
 */
void
registerVibeApi(sol::state_view lua);

}  // namespace vibe::lua
