#pragma once

#include "lua/lua_types.hpp"
#include "util/monadic_pipe.hpp"  // IWYU pragma: keep

#include <fn/transform.hpp>
#include <nlohmann/json.hpp>  // IWYU pragma: keep
#include <nlohmann/json_fwd.hpp>
#include <sol/state_view.hpp>
#include <sol/table.hpp>

#include <cstdint>
#include <expected>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vibe {

struct Context;

}  // namespace vibe

/**
 * @brief Internal conversions and bindings for the Lua API.
 *
 * Converts between native results, documentation contexts, JSON, and Lua values and registers Tree-sitter usertypes.
 */
namespace vibe::lua::detail {

/**
 * @brief A table converted to JSON once by `vibe.templates.freeze`; cached renders reuse the JSON while the id is unchanged.
 */
struct FrozenJson {
    nlohmann::json value;
    std::uint64_t id{};
};

void
updateCachedJson(
    sol::table const& table,
    nlohmann::json& json,
    std::unordered_map<std::string, std::uint64_t>& frozenIds
);

/**
 * @brief Converts an std::expected to a LuaResult.
 *
 * @tparam T The value type of the expected
 * @param lua The Lua state view
 * @param result The expected result to convert
 * @return A LuaResult representing the expected result
 */
template <typename T>
[[nodiscard]] LuaResult
expectedToLuaResult(sol::state_view lua, std::expected<T, std::string>&& result)
{
    auto toLua = [&lua](auto&&... values) {
        if constexpr (std::is_void_v<T>) {
            return LuaResult(lua);
        } else if constexpr (std::is_same_v<T, std::vector<std::string>>) {
            auto const& strings = (values, ...);
            sol::table luaTable = lua.create_table(strings.size());
            auto index = 1uz;
            for (auto const& str : strings)
                luaTable[index++] = str;

            return LuaResult(lua, sol::make_object(lua, std::move(luaTable)));
        } else {
            return LuaResult(lua, sol::make_object(lua, std::forward<decltype(values)>(values)...));
        }
    };

    auto luaResult = std::move(result) | fn::transform(toLua);
    if (!luaResult)
        return LuaResult(lua, std::move(luaResult).error());

    return std::move(*luaResult);
}

/**
 * @brief Converts a Context to a Lua table.
 *
 * @param lua The Lua state view
 * @param ctx The Context to convert
 * @return A Lua table representing the Context
 */
[[nodiscard]] std::expected<sol::table, std::string>
contextToLua(sol::state_view lua, Context const& ctx);

/**
 * Convert a parsed JSON value to Lua values, using one-based array indices.
 */
[[nodiscard]] sol::object
jsonToLua(sol::state_view lua, nlohmann::json const& value);

/**
 * @brief Converts a Lua table to JSON.
 *
 * @param table The Lua table to convert
 * @return A JSON object representing the Lua table
 */
[[nodiscard]] nlohmann::json
luaTableToJson(sol::table const& table);

}  // namespace vibe::lua::detail
