#include "app/spells_command.hpp"

#include "app/app_error.hpp"
#include "app/command_line.hpp"
#include "app/spell_catalog.hpp"
#include "lua/lua_script_runner.hpp"
#include "util/output.hpp"

#include <algorithm>
#include <cstddef>
#include <expected>
#include <format>
#include <string>

namespace vibe::app {

std::expected<lua::ScriptOutcome, AppError>
execute(SpellsCommand const& command)
{
    static constexpr auto kInfo = "info";

    auto const user = spells::UserDirectories::fromEnvironment();
    auto const directories = spells::searchDirectories(command.root, user);
    auto const entries = spells::list(directories);
    if (entries.empty()) {
        auto const text = std::format("No spells found in {}.", spells::displayDirectories(directories, user));
        output::message(output::MessageLevel{kInfo}, output::MessageText{text});
        return lua::ScriptOutcome::Passed;
    }

    std::size_t nameWidth = 0;
    std::size_t pathWidth = 0;
    for (auto const& entry : entries) {
        nameWidth = std::max(nameWidth, entry.name.size());
        pathWidth = std::max(pathWidth, spells::displayPath(entry.path, user).size());
    }

    for (auto const& entry : entries) {
        auto const path = spells::displayPath(entry.path, user);
        auto const summary = spells::summary(entry.path);
        if (summary.empty()) {
            output::print(std::format("{:<{}}{}", entry.name, nameWidth + 2, path));
        } else {
            output::print(std::format("{:<{}}{:<{}}{}", entry.name, nameWidth + 2, path, pathWidth + 2, summary));
        }

        for (auto const& hidden : entry.shadowed)
            output::print(std::format("{:{}}hides {}", "", nameWidth + 2, spells::displayPath(hidden, user)));
    }

    return lua::ScriptOutcome::Passed;
}

}  // namespace vibe::app
