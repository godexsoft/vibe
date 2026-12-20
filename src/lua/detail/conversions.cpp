#include "lua/detail/conversions.hpp"

#include "core/profile.hpp"
#include "core/types.hpp"
#include "lua/detail/native_context_lua.hpp"

#include <lauxlib.h>
#include <lua.h>
#include <nlohmann/json.hpp>
#include <nlohmann/json_fwd.hpp>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <ranges>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace vibe::lua::detail {
namespace {

constexpr auto kUnhandledJsonTypeLog = "Unhandled JSON type during conversion to Lua table";
constexpr auto kUnhandledArrayValueLog = "Unhandled Lua type '{}' in array conversion, using null.";
constexpr auto kSkippedObjectKeyLog = "Skipping non-string/integer key type '{}' in object conversion.";
constexpr auto kUnhandledObjectValueLog = "Unhandled Lua type '{}' for key '{}' in object conversion, using null.";

bool
isLuaInteger(sol::object const& value)
{
    auto* state = value.lua_state();
    value.push();

    auto const integer = lua_isinteger(state, -1) != 0;
    lua_pop(state, 1);

    return integer;
}

}  // namespace

std::expected<sol::table, std::string>
contextToLua(sol::state_view lua, Context const& ctx)
{
    core::profile::Timer const timer("nativeToLua");
    return contextToLuaDirect(lua, ctx);
}

namespace {

/**
 * @brief Pushes a JSON value onto the Lua stack, building tables with the raw C API.
 *
 * Context tables are large, so this avoids sol2's per-assignment proxies and presizes every table.
 */
void
pushJson(lua_State* state, nlohmann::json const& value)
{
    static constexpr auto kJsonNestingError = "JSON nesting too deep for the Lua stack";

    luaL_checkstack(state, 3, kJsonNestingError);
    switch (value.type()) {
        case nlohmann::json::value_t::string: {
            auto const& text = value.get_ref<std::string const&>();
            lua_pushlstring(state, text.data(), text.size());
            return;
        }
        case nlohmann::json::value_t::number_integer:
            lua_pushinteger(state, static_cast<lua_Integer>(value.get<std::int64_t>()));
            return;
        case nlohmann::json::value_t::number_unsigned:
            lua_pushinteger(state, static_cast<lua_Integer>(value.get<std::uint64_t>()));
            return;
        case nlohmann::json::value_t::number_float:
            lua_pushnumber(state, value.get<double>());
            return;
        case nlohmann::json::value_t::boolean:
            lua_pushboolean(state, value.get<bool>() ? 1 : 0);
            return;
        case nlohmann::json::value_t::array: {
            lua_createtable(state, static_cast<int>(value.size()), 0);
            lua_Integer index = 1;
            for (auto const& element : value) {
                pushJson(state, element);
                lua_rawseti(state, -2, index++);
            }

            return;
        }
        case nlohmann::json::value_t::object: {
            lua_createtable(state, 0, static_cast<int>(value.size()));
            for (auto const& [key, element] : value.items()) {
                lua_pushlstring(state, key.data(), key.size());
                pushJson(state, element);
                lua_rawset(state, -3);
            }

            return;
        }
        case nlohmann::json::value_t::null:
            lua_pushnil(state);
            return;
        default:
            spdlog::warn(kUnhandledJsonTypeLog);
            lua_pushnil(state);
            return;
    }
}

}  // namespace

sol::object
jsonToLua(sol::state_view lua, nlohmann::json const& val)
{
    lua_State* state = lua.lua_state();
    pushJson(state, val);
    sol::object result(state, -1);
    lua_pop(state, 1);

    return result;
}

nlohmann::json
luaTableToJson(sol::table const& table)
{
    nlohmann::json json = nlohmann::json::object();
    bool isArray = true;
    auto maxIndex = 0uz;
    auto elementCount = 0uz;

    for (auto const& [key, value] : table) {
        elementCount++;
        if (key.is<int>()) {
            int const index = key.as<int>();
            if (index <= 0) {
                isArray = false;
            } else {
                maxIndex = std::max(maxIndex, static_cast<std::size_t>(index));
            }
        } else {
            isArray = false;
        }
    }

    if (isArray && elementCount > 0 && maxIndex != elementCount)
        isArray = false;

    if (elementCount == 0) {
        if (isArray)
            return nlohmann::json::array();

        return nlohmann::json::object();
    }

    if (isArray) {
        json = nlohmann::json::array();
        json.get_ref<nlohmann::json::array_t&>().resize(elementCount);
        for (auto const i : std::views::iota(1uz, elementCount + 1)) {
            sol::object const value = table[i];
            sol::type const type = value.get_type();

            if (type == sol::type::string) {
                json[i - 1] = value.as<std::string>();
            } else if (type == sol::type::number) {
                if (isLuaInteger(value)) {
                    json[i - 1] = value.as<int64_t>();
                } else {
                    json[i - 1] = value.as<double>();
                }
            } else if (type == sol::type::boolean) {
                json[i - 1] = value.as<bool>();
            } else if (type == sol::type::table) {
                json[i - 1] = luaTableToJson(value.as<sol::table>());
            } else if (type == sol::type::userdata && value.is<FrozenJson>()) {
                json[i - 1] = value.as<FrozenJson const&>().value;
            } else if (type == sol::type::lua_nil) {
                json[i - 1] = nullptr;
            } else {
                json[i - 1] = nullptr;
                spdlog::warn(kUnhandledArrayValueLog, sol::type_name(table.lua_state(), type));
            }
        }
    } else {
        json = nlohmann::json::object();
        for (auto const& [key, value] : table) {
            std::string kStr;
            if (key.is<std::string>()) {
                kStr = key.as<std::string>();
            } else if (key.is<int>()) {
                kStr = std::to_string(key.as<int>());
            } else {
                spdlog::trace(kSkippedObjectKeyLog, sol::type_name(table.lua_state(), key.get_type()));
                continue;
            }

            sol::type const type = value.get_type();
            if (type == sol::type::string) {
                json[kStr] = value.as<std::string>();
            } else if (type == sol::type::number) {
                if (isLuaInteger(value)) {
                    json[kStr] = value.as<int64_t>();
                } else {
                    json[kStr] = value.as<double>();
                }
            } else if (type == sol::type::boolean) {
                json[kStr] = value.as<bool>();
            } else if (type == sol::type::table) {
                json[kStr] = luaTableToJson(value.as<sol::table>());
            } else if (type == sol::type::userdata && value.is<FrozenJson>()) {
                json[kStr] = value.as<FrozenJson const&>().value;
            } else if (type == sol::type::lua_nil) {
                json[kStr] = nullptr;
            } else {
                json[kStr] = nullptr;
                spdlog::trace(kUnhandledObjectValueLog, sol::type_name(table.lua_state(), type), kStr);
            }
        }
    }

    return json;
}

void
updateCachedJson(
    sol::table const& table,
    nlohmann::json& json,
    std::unordered_map<std::string, std::uint64_t>& frozenIds
)
{
    std::unordered_set<std::string> seen;
    for (auto const& [key, value] : table) {
        std::string name;
        if (key.is<std::string>()) {
            name = key.as<std::string>();
        } else if (key.is<int>()) {
            name = std::to_string(key.as<int>());
        } else {
            continue;
        }

        seen.insert(name);
        if (value.get_type() == sol::type::userdata && value.is<FrozenJson>()) {
            auto const& frozen = value.as<FrozenJson const&>();
            if (auto const it = frozenIds.find(name); it != frozenIds.end() && it->second == frozen.id)
                continue;

            json[name] = frozen.value;
            frozenIds[name] = frozen.id;
            continue;
        }

        frozenIds.erase(name);
        auto const type = value.get_type();
        if (type == sol::type::string) {
            json[name] = value.as<std::string>();
        } else if (type == sol::type::number) {
            json[name] = isLuaInteger(value) ? nlohmann::json(value.as<int64_t>()) : nlohmann::json(value.as<double>());
        } else if (type == sol::type::boolean) {
            json[name] = value.as<bool>();
        } else if (type == sol::type::table) {
            json[name] = luaTableToJson(value.as<sol::table>());
        } else {
            json[name] = nullptr;
        }
    }

    for (auto it = json.begin(); it != json.end();) {
        if (!seen.contains(it.key())) {
            frozenIds.erase(it.key());
            it = json.erase(it);
        } else {
            ++it;
        }
    }
}

}  // namespace vibe::lua::detail
