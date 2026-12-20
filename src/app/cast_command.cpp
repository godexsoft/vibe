#include "app/cast_command.hpp"

#include "app/app_error.hpp"
#include "app/command_line.hpp"
#include "app/spell_catalog.hpp"
#include "core/execution.hpp"
#include "core/types.hpp"
#include "lua/lua_script_runner.hpp"
#include "util/monadic_pipe.hpp"  // IWYU pragma: keep

#include <fn/and_then.hpp>
#include <spdlog/spdlog.h>

#include <expected>
#include <filesystem>
#include <format>
#include <string>
#include <utility>
#include <variant>

namespace vibe::app {
namespace {

/**
 * @brief The Lua file a cast runs: the nearest file for a spell name, or the file given with `--spell`.
 */
std::expected<ScriptPath, AppError>
findSpell(CastCommand const& command)
{
    if (auto const* file = std::get_if<std::filesystem::path>(&command.spell)) {
        if (!std::filesystem::is_regular_file(*file))
            return std::unexpected(AppError{std::format("Spell file '{}' not found.", file->string())});

        return ScriptPath(*file);
    }

    auto const& name = std::get<std::string>(command.spell);
    auto const user = spells::UserDirectories::fromEnvironment();
    auto const directories = spells::searchDirectories(command.root, user);
    if (auto path = spells::find(name, directories))
        return ScriptPath(std::move(*path));

    return std::unexpected(
        AppError{std::format(
            "Spell '{}' not found in {}. Run 'spells' to list them.",
            name,
            spells::displayDirectories(directories, user)
        )}
    );
}

/**
 * @brief Runs a spell file and reports how it completed.
 */
std::expected<lua::ScriptOutcome, AppError>
runSpell(ScriptPath const& script, SpellArguments const& arguments, std::filesystem::path const& root)
{
    static constexpr auto kCastingSpell = "Casting spell: {} ({} {})";
    static constexpr auto kThread = "thread";
    static constexpr auto kThreads = "threads";
    static constexpr auto kSpellCasted = "Spell casted ~.~";
    static constexpr auto kSpellReportedFailure = "Spell reported failure.";

    auto const threads = core::ExecutionContext::getInstance().threadCount();
    spdlog::info(kCastingSpell, script.value_of().string(), threads, threads == 1 ? kThread : kThreads);
    lua::LuaScriptRunner runner(script, arguments, root);
    auto const result = runner.execute();
    if (!result)
        return std::unexpected(AppError{result.error()});

    if (*result == lua::ScriptOutcome::Passed) {
        spdlog::info(kSpellCasted);
    } else {
        spdlog::warn(kSpellReportedFailure);
    }

    return *result;
}

}  // namespace

std::expected<lua::ScriptOutcome, AppError>
execute(CastCommand const& command)
{
    return findSpell(command)
        | fn::and_then([&](ScriptPath const& script) { return runSpell(script, command.arguments, command.root); });
}

}  // namespace vibe::app
