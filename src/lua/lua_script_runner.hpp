#pragma once

#include "core/types.hpp"

#include <sol/state.hpp>

#include <expected>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace vibe::lua {

/**
 * @brief The lookup root used when a cast does not specify one.
 */
inline constexpr auto kDefaultSpellRoot = ".";

/**
 * @brief The result of a Lua spell that ran to completion.
 */
enum class ScriptOutcome {
    /**
     * @brief The spell returned true.
     */
    Passed,
    /**
     * @brief The spell returned false.
     */
    Failed,
};

/**
 * @brief Runs a Lua script with the Vibe API registered as the `vibe` table.
 * @ingroup vibe_lua
 */
class LuaScriptRunner {
public:
    /**
     * @brief Creates a runner for a script.
     *
     * @param scriptPath The script to run
     * @param arguments Named spell arguments exposed as `vibe.args`
     * @param root Spell lookup root exposed as `vibe.root`
     */
    explicit LuaScriptRunner(
        ScriptPath scriptPath,
        std::vector<std::pair<std::string, std::string>> arguments = {},
        std::filesystem::path root = kDefaultSpellRoot
    );

    /**
     * @brief Runs the script.
     *
     * @return Passed for `true`, Failed for `false`, or an execution error
     */
    [[nodiscard]] std::expected<ScriptOutcome, std::string>
    execute();

private:
    ScriptPath scriptPath_;
    std::filesystem::path root_;
    std::vector<std::pair<std::string, std::string>> arguments_;
    sol::state lua_;
    bool luaLibsOpened_ = false;
};

}  // namespace vibe::lua
