#include "lua/finding_session.hpp"

#include "lua/fixit.hpp"
#include "render/finding.hpp"
#include "render/finding_report.hpp"

#include <lua.h>
#include <sol/error.hpp>
#include <sol/state_view.hpp>
#include <sol/table.hpp>
#include <sol/types.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace vibe::lua {
namespace {

constexpr auto kFile = "file";
constexpr auto kLine = "line";
constexpr auto kColumn = "column";
constexpr auto kEndLine = "endLine";
constexpr auto kEndColumn = "endColumn";
constexpr auto kRule = "rule";
constexpr auto kMessage = "message";
constexpr auto kSeverity = "severity";
constexpr auto kFix = "fix";
constexpr auto kFixit = "fixit";
constexpr auto kMissingText = "a finding needs a {}";
constexpr auto kBadNumber = "{} of a finding must be a whole number of at least 1";
constexpr auto kMissingLine = "a finding needs a line";
constexpr auto kLooseColumn = "endColumn of a finding needs endLine";
constexpr auto kBackwards = "a finding ends before it starts";
constexpr auto kBadSeverity = "severity of a finding must be error, warning, or note";
constexpr auto kBadFix = "fix of a finding must be a table";

constexpr std::string_view kError = "error";
constexpr std::string_view kWarning = "warning";
constexpr std::string_view kNote = "note";

constexpr auto kSeverities = std::to_array<std::pair<std::string_view, render::Severity>>({
    {kError, render::Severity::Error},
    {kWarning, render::Severity::Warning},
    {kNote, render::Severity::Note},
});

std::string
textOf(sol::table const& spec, std::string_view key)
{
    auto const value = spec.get<sol::object>(key);
    if (value.get_type() != sol::type::string)
        throw sol::error(std::format(kMissingText, key));

    return value.as<std::string>();
}

std::optional<std::size_t>
numberOf(sol::table const& spec, std::string_view key)
{
    auto const value = spec.get<sol::object>(key);
    if (!value.valid())
        return std::nullopt;

    // Lua converts only numbers without a fraction; sol would cut the fraction off.
    auto isWhole = 0;
    auto* const lua = value.lua_state();
    value.push();
    auto const number = lua_tointegerx(lua, -1, &isWhole);
    lua_pop(lua, 1);
    if (value.get_type() != sol::type::number || isWhole == 0 || number < 1)
        throw sol::error(std::format(kBadNumber, key));

    return static_cast<std::size_t>(number);
}

std::optional<render::Position>
positionOf(sol::table const& spec, std::string_view lineKey, std::string_view columnKey)
{
    return numberOf(spec, lineKey).transform([&](std::size_t line) {
        return render::Position{.line = line, .column = numberOf(spec, columnKey)};
    });
}

render::Severity
severityOf(sol::table const& spec)
{
    auto const value = spec.get<sol::object>(kSeverity);
    if (!value.valid())
        return render::Severity::Warning;

    auto const* const known = value.get_type() == sol::type::string
        ? std::ranges::find(kSeverities, value.as<std::string_view>(), &decltype(kSeverities)::value_type::first)
        : kSeverities.end();
    if (known == kSeverities.end())
        throw sol::error(kBadSeverity);

    return known->second;
}

}  // namespace

void
FindingSession::add(sol::table const& spec, FixitSession& fixits)
{
    auto const start = positionOf(spec, kLine, kColumn);
    if (!start.has_value())
        throw sol::error(kMissingLine);

    auto const end = positionOf(spec, kEndLine, kEndColumn);
    if (!end.has_value() && numberOf(spec, kEndColumn).has_value())
        throw sol::error(kLooseColumn);

    auto const isBackwards = end.has_value()
        && (end->line < start->line
            || (end->line == start->line && end->column.has_value() && end->column < start->column));
    if (isBackwards)
        throw sol::error(kBackwards);

    render::Finding finding{
        .file = textOf(spec, kFile),
        .start = *start,
        .end = end,
        .rule = textOf(spec, kRule),
        .message = textOf(spec, kMessage),
        .severity = severityOf(spec),
    };
    if (auto const fix = spec.get<sol::object>(kFix); fix.valid()) {
        if (fix.get_type() != sol::type::table)
            throw sol::error(kBadFix);

        fixits.add(fix.as<sol::table>());
        finding.fixit = fixits.fixes().size();
    }

    findings_.push_back(std::move(finding));
}

sol::table
FindingSession::list(sol::state_view lua) const
{
    auto listed = lua.create_table();
    for (auto const& finding : findings_) {
        auto entry = lua.create_table();
        auto const setNumber = [&](std::string_view key, std::optional<std::size_t> value) { entry[key] = value; };
        entry[kFile] = finding.file;
        entry[kLine] = finding.start.line;
        setNumber(kColumn, finding.start.column);
        if (finding.end.has_value()) {
            entry[kEndLine] = finding.end->line;
            setNumber(kEndColumn, finding.end->column);
        }

        entry[kRule] = finding.rule;
        entry[kMessage] = finding.message;
        entry[kSeverity] =
            std::ranges::find(kSeverities, finding.severity, &decltype(kSeverities)::value_type::second)->first;
        setNumber(kFixit, finding.fixit);
        listed.add(entry);
    }

    return listed;
}

void
FindingSession::clear()
{
    findings_.clear();
}

void
FindingSession::report()
{
    render::report(std::exchange(findings_, {}));
}

}  // namespace vibe::lua
