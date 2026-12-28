#include "lua/detail/plain_value.hpp"

#include <lauxlib.h>
#include <lua.h>
#include <sol/object.hpp>
#include <sol/stack.hpp>
#include <sol/state_view.hpp>
#include <sol/table.hpp>
#include <sol/types.hpp>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <ranges>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>

namespace vibe::lua::detail {
namespace {

// Results are records and lists a few levels deep; anything deeper is almost certainly a cycle.
constexpr auto kMaxDepth = 64uz;

constexpr auto kTooDeepError = "plain data nests deeper than {} tables, or a table contains itself";
constexpr auto kUnsupportedTypeError = "plain data holds only nil, booleans, numbers, strings, and tables, not a {}";

std::expected<PlainValue, std::string>
copy(sol::object const& object, std::size_t depth)
{
    switch (object.get_type()) {
        case sol::type::lua_nil:
        case sol::type::none:
            return PlainValue{};
        case sol::type::boolean:
            return PlainValue{.value = object.as<bool>()};
        case sol::type::number: {
            auto const pushed = sol::stack::push_pop(object);
            if (lua_isinteger(object.lua_state(), -1) != 0)
                return PlainValue{.value = object.as<std::int64_t>()};

            return PlainValue{.value = object.as<double>()};
        }
        case sol::type::string:
            return PlainValue{.value = object.as<std::string>()};
        case sol::type::table: {
            if (depth >= kMaxDepth)
                return std::unexpected(std::format(kTooDeepError, kMaxDepth));

            // A table iterator keeps stack slots alive while its children are copied recursively.
            if (depth == 0 && lua_checkstack(object.lua_state(), static_cast<int>(kMaxDepth * 4)) == 0)
                return std::unexpected(std::format(kTooDeepError, kMaxDepth));

            PlainTable table;
            for (auto const& [key, value] : object.as<sol::table>()) {
                auto plainKey = copy(key, depth + 1);
                if (not plainKey.has_value())
                    return std::unexpected(std::move(plainKey).error());

                auto plainValue = copy(value, depth + 1);
                if (not plainValue.has_value())
                    return std::unexpected(std::move(plainValue).error());

                table.keys.push_back(*std::move(plainKey));
                table.values.push_back(*std::move(plainValue));
            }

            return PlainValue{.value = std::move(table)};
        }
        default:
            return std::unexpected(
                std::format(kUnsupportedTypeError, sol::type_name(object.lua_state(), object.get_type()))
            );
    }
}

/**
 * @brief Pushes plain data onto the Lua stack.
 *
 * Tables are filled in place on the stack. A `sol::object` for every key and value would register a reference each,
 * which dominates large results.
 *
 * @param lua The Lua state whose stack receives the value
 * @param value The value to push
 */
void
push(lua_State* lua, PlainValue const& value)
{
    // Room for a table with one key and value; nested values check for their own.
    static constexpr auto kSlots = 3;

    luaL_checkstack(lua, kSlots, nullptr);
    std::visit(
        [&](auto const& held) {
            using Held = std::decay_t<decltype(held)>;
            if constexpr (std::is_same_v<Held, std::monostate>) {
                lua_pushnil(lua);
            } else if constexpr (std::is_same_v<Held, PlainTable>) {
                // Lists are the common large tables; their first key is 1.
                auto const* first = held.keys.empty() ? nullptr : std::get_if<std::int64_t>(&held.keys.front().value);
                auto const isList = first != nullptr && *first == 1;
                auto const size = static_cast<int>(held.keys.size());
                lua_createtable(lua, isList ? size : 0, isList ? 0 : size);
                for (auto const& [key, entry] : std::views::zip(held.keys, held.values)) {
                    push(lua, key);
                    push(lua, entry);
                    lua_rawset(lua, -3);
                }
            } else {
                sol::stack::push(lua, held);
            }
        },
        value.value
    );
}

}  // namespace

std::expected<PlainValue, std::string>
toPlain(sol::object const& object)
{
    return copy(object, 0);
}

sol::object
fromPlain(sol::state_view lua, PlainValue const& value)
{
    push(lua.lua_state(), value);

    return sol::stack::pop<sol::object>(lua.lua_state());
}

}  // namespace vibe::lua::detail
