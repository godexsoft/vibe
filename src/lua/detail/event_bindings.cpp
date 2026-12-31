#include "lua/detail/event_bindings.hpp"

#include "core/types.hpp"
#include "live/event_source.hpp"
#include "live/file_watch.hpp"
#include "live/message_reader.hpp"
#include "lua/lua_types.hpp"
#include "util/pattern_string.hpp"

#include <sol/sol.hpp>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <expected>
#include <filesystem>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

namespace vibe::lua::detail {
namespace {

using live::Event;
using live::EventSource;

constexpr auto kEventsType = "Events";
constexpr auto kNextKey = "next";
constexpr auto kKindKey = "kind";
constexpr auto kTextKey = "text";
constexpr auto kFilesKey = "files";
constexpr auto kMessagesKey = "messages";
constexpr auto kPathsKey = "paths";
constexpr auto kPatternsKey = "patterns";
constexpr auto kMessageKind = "message";
constexpr auto kChangedKind = "changed";
constexpr auto kClosedKind = "closed";
constexpr auto kListError = "vibe.events: paths and patterns must be lists of strings";
constexpr auto kNothingToWaitForError = "vibe.events: needs messages = true or paths";

std::expected<std::vector<std::string>, std::string>
stringList(sol::object const& value)
{
    if (!value.is<sol::table>())
        return std::unexpected(kListError);

    auto const table = value.as<sol::table>();
    std::vector<std::string> strings;
    for (auto const& [key, item] : table) {
        if (!item.is<std::string>())
            return std::unexpected(kListError);

        strings.push_back(item.as<std::string>());
    }

    return strings;
}

std::expected<live::FileWatch, std::string>
startWatch(sol::object const& paths, sol::object const& patterns)
{
    auto const directories = stringList(paths);
    if (!directories.has_value())
        return std::unexpected(directories.error());

    auto const expressions = stringList(patterns);
    if (!expressions.has_value())
        return std::unexpected(expressions.error());

    return live::FileWatch::start(
        std::vector<DirectoryPath>(directories->begin(), directories->end()),
        std::vector<util::PatternString>(expressions->begin(), expressions->end())
    );
}

std::optional<std::chrono::milliseconds>
timeoutOf(sol::optional<double> seconds)
{
    if (!seconds)
        return std::nullopt;

    // More than a day makes no difference, and larger numbers would not fit.
    static constexpr auto kLongest = std::chrono::duration<double>(std::chrono::days(1));
    auto const timeout =
        std::clamp(std::chrono::duration<double>(*seconds), std::chrono::duration<double>(0), kLongest);

    return std::chrono::ceil<std::chrono::milliseconds>(timeout);
}

sol::object
eventTable(sol::state_view lua, Event const& event)
{
    auto table = lua.create_table();
    switch (event.kind) {
        case Event::Kind::Message:
            table[kKindKey] = kMessageKind;
            table[kTextKey] = event.text;
            break;
        case Event::Kind::Changed:
            table[kKindKey] = kChangedKind;
            table[kFilesKey] = sol::as_table(
                event.files
                | std::views::transform([](std::filesystem::path const& file) { return file.string(); })
                | std::ranges::to<std::vector>()
            );
            break;
        case Event::Kind::Closed:
            table[kKindKey] = kClosedKind;
            break;
    }

    return table;
}

sol::object
nextEvent(EventSource& events, sol::optional<double> seconds, sol::this_state state)
{
    auto event = events.next(timeoutOf(seconds));
    if (!event.has_value())
        throw sol::error(event.error());

    return event->has_value() ? eventTable(state, **event) : sol::object(sol::lua_nil);
}

}  // namespace

void
registerEventTypes(sol::state_view lua)
{
    lua.new_usertype<EventSource>(kEventsType, sol::no_constructor, kNextKey, nextEvent);
}

LuaResult
openEvents(sol::this_state state, sol::table const& options)
{
    sol::state_view const lua(state);
    std::optional<live::MessageReader> messages;
    if (options.get_or(kMessagesKey, false))
        messages.emplace(STDIN_FILENO);

    std::optional<live::FileWatch> watch;
    if (sol::object const paths = options[kPathsKey]; paths.valid()) {
        auto started = startWatch(paths, options[kPatternsKey]);
        if (!started.has_value())
            return LuaResult(lua, std::move(started).error());

        watch = std::move(*started);
    }

    if (!messages.has_value() && !watch.has_value())
        return LuaResult(lua, std::string(kNothingToWaitForError));

    return LuaResult(lua, sol::make_object(lua, EventSource(std::move(messages), std::move(watch))));
}

}  // namespace vibe::lua::detail
