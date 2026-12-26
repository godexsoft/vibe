#include "app/spells_command.hpp"

#include "app/app_error.hpp"
#include "app/command_line.hpp"
#include "app/spell_catalog.hpp"
#include "lua/lua_script_runner.hpp"
#include "util/output.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace vibe::app {
namespace {

constexpr auto kWhitespace = " \t\r";
constexpr auto kCommentPrefix = "--";
constexpr auto kNoDescription = "No description available";
constexpr auto kUsagePrefix = "Usage: ";
constexpr auto kExamplePrefix = "Example: ";
constexpr auto kVibePrefix = "vibe ";
constexpr auto kUsageHeading = "Usage:";
constexpr auto kParametersHeading = "Parameters:";
constexpr auto kNotesHeading = "Notes:";
constexpr auto kSourceHeading = "Source:";
constexpr auto kIndent = "  ";
constexpr auto kOptional = " (optional)";
constexpr auto kExample = "example:";

std::string
trim(std::string text)
{
    auto const first = text.find_first_not_of(kWhitespace);
    if (first == std::string::npos)
        return {};

    auto const last = text.find_last_not_of(kWhitespace);

    return text.substr(first, last - first + 1);
}

std::vector<std::string>
header(std::filesystem::path const& path)
{
    std::ifstream file(path);
    std::vector<std::string> lines;
    std::string line;
    while (std::getline(file, line) && line.starts_with(kCommentPrefix))
        lines.push_back(trim(line.substr(2)));

    return lines;
}

struct Parameter {
    std::string name;
    std::string example;
    bool optional;
};

std::vector<Parameter>
parameters(std::span<std::string const> usages)
{
    std::vector<Parameter> result;
    std::set<std::string> seen;
    for (auto const& usage : usages) {
        for (auto equal = usage.find('='); equal != std::string::npos; equal = usage.find('=', equal + 1)) {
            auto first = equal;
            while (first > 0) {
                auto const ch = usage[first - 1];
                if (std::isalnum(static_cast<unsigned char>(ch)) == 0 && ch != '_' && ch != '-')
                    break;

                --first;
            }

            if (first == equal)
                continue;

            auto const name = usage.substr(first, equal - first);
            if (!seen.insert(name).second)
                continue;

            auto last = equal + 1;
            while (last < usage.size() && usage[last] != ' ' && usage[last] != '\t' && usage[last] != ']')
                ++last;

            int brackets = 0;
            for (auto index = std::size_t{0}; index < first; ++index) {
                if (usage[index] == '[') {
                    ++brackets;
                } else if (usage[index] == ']') {
                    --brackets;
                }
            }

            result.push_back({
                .name = name,
                .example = usage.substr(equal + 1, last - equal - 1),
                .optional = brackets > 0,
            });
        }
    }

    return result;
}

}  // namespace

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

std::expected<lua::ScriptOutcome, AppError>
execute(HelpCommand const& command)
{
    auto const user = spells::UserDirectories::fromEnvironment();
    auto const directories = spells::searchDirectories(command.root, user);
    auto const path = spells::find(command.spell, directories);

    if (not path.has_value()) {
        return std::unexpected(
            AppError{
                std::format("Spell '{}' not found in {}.", command.spell, spells::displayDirectories(directories, user))
            }
        );
    }

    auto const comments = header(*path);
    output::print(std::format("{} — {}", command.spell, comments.empty() ? kNoDescription : comments.front()));

    std::vector<std::string> usages;
    std::vector<std::string> notes;
    bool continuingUsage = false;

    for (auto const& line : std::span(comments).subspan(std::min(std::size_t{1}, comments.size()))) {
        if (line.starts_with(kUsagePrefix) || line.starts_with(kExamplePrefix)) {
            usages.push_back(line.substr(line.find(':') + 2));
            continuingUsage = true;
        } else if (continuingUsage && line.starts_with(kVibePrefix)) {
            usages.push_back(line);
        } else {
            continuingUsage = false;
            if (!line.empty())
                notes.push_back(line);
        }
    }

    if (!usages.empty()) {
        output::print("");
        output::print(kUsageHeading);
        for (auto const& usage : usages)
            output::print(kIndent + usage);

        auto const params = parameters(usages);
        if (!params.empty()) {
            output::print("");
            output::print(kParametersHeading);
            std::size_t width = 0;
            for (auto const& param : params)
                width = std::max(width, param.name.size() + (param.optional ? std::string_view(kOptional).size() : 0));

            for (auto const& param : params) {
                auto const label = param.name + (param.optional ? kOptional : "");
                output::print(std::format("  {:<{}}  {} {}", label, width, kExample, param.example));
            }
        }
    }

    if (!notes.empty()) {
        output::print("");
        output::print(kNotesHeading);
        for (auto const& note : notes)
            output::print(kIndent + note);
    }

    output::print("");
    output::print(std::format("{} {}", kSourceHeading, spells::displayPath(*path, user)));

    return lua::ScriptOutcome::Passed;
}

}  // namespace vibe::app
