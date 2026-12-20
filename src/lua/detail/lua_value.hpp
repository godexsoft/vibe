#pragma once

#include "core/types.hpp"

extern "C" {
#include <lua.h>
}
#include <sol/object.hpp>
#include <sol/state_view.hpp>
#include <sol/table.hpp>

#include <filesystem>
#include <initializer_list>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_set>
#include <utility>

namespace vibe::lua::detail {

class LuaValue;
lua_State*
luaValueState();

// The native serializers below write straight into Lua tables. They share the
// same field schema as render/serialization.cpp, but never allocate JSON.
template <class T>
void
toLua(LuaValue&, T const&);

// Every model type serialized by render/serialization.cpp has a native counterpart.
#define VIBE_LUA_VALUE_TYPE(Type) void toLua(LuaValue&, Type const&);
VIBE_SERIALIZED_MODEL_TYPES(VIBE_LUA_VALUE_TYPE)
#undef VIBE_LUA_VALUE_TYPE

/**
 * @brief A Lua value the model serializers write into.
 *
 * Members and elements write straight into their slot in the parent table.
 */
class LuaValue {
public:
    LuaValue();
    LuaValue(LuaValue const& other);
    LuaValue(LuaValue&& other) noexcept = default;
    LuaValue(std::initializer_list<std::pair<std::string, LuaValue>> members);

    template <class T>
        requires(!std::same_as<std::remove_cvref_t<T>, LuaValue>)
    LuaValue(T const& value)
        : LuaValue()
    {
        *this = value;
    }

    static LuaValue
    array();
    static LuaValue
    object();

    template <class T>
    LuaValue&
    operator=(T const& value)
    {
        if (disabled_)
            return *this;

        push(value);
        assignTop();

        return *this;
    }
    LuaValue&
    operator=(LuaValue const& value);
    LuaValue&
    operator=(LuaValue&& value);
    LuaValue&
    operator=(std::initializer_list<std::pair<std::string, LuaValue>> members);

    LuaValue
    operator[](std::string const& key);
    LuaValue
    operator[](char const* key)
    {
        return (*this)[std::string(key)];
    }
    LuaValue
    operator[](std::string_view key)
    {
        return (*this)[std::string(key)];
    }
    LuaValue
    pushBack(LuaValue value);
    LuaValue
    emplaceBack(LuaValue value)
    {
        return pushBack(std::move(value));
    }

    [[nodiscard]] sol::object
    get() const;
    void
    setAllowedFields(std::unordered_set<std::string> const* fields)
    {
        allowedFields_ = fields;
    }
    [[nodiscard]] bool
    contains(std::string const& key)
    {
        return table()[key].valid() && table()[key].get_type() != sol::type::lua_nil;
    }

private:
    LuaValue(sol::table parent, std::string key);
    LuaValue(sol::table parent, std::size_t index);
    void
    assign(sol::object value);
    void
    assignTop();
    [[nodiscard]] sol::table
    table();

    template <class T>
    static void
    push(T const& value)
    {
        // Instantiations that take only the LuaValue or toLua branch never pass the state to the Lua C API,
        // so clang-tidy, which sees one instantiation at a time, would make the pointee const for all of them.
        auto* lua = luaValueState();  // NOLINT(misc-const-correctness)
        using V = std::remove_cvref_t<T>;
        if constexpr (std::same_as<V, LuaValue>) {
            value.get().push();
        } else if constexpr (std::same_as<V, std::filesystem::path>) {
            auto const text = value.string();
            lua_pushlstring(lua, text.data(), text.size());
        } else if constexpr (std::is_convertible_v<V, std::string_view>) {
            auto const text = std::string_view(value);
            lua_pushlstring(lua, text.data(), text.size());
        } else if constexpr (std::is_arithmetic_v<V>) {
            if constexpr (std::same_as<V, bool>) {
                lua_pushboolean(lua, value);
            } else if constexpr (std::is_floating_point_v<V>) {
                lua_pushnumber(lua, value);
            } else {
                lua_pushinteger(lua, static_cast<lua_Integer>(value));
            }
        } else if constexpr (requires {
                                 value.has_value();
                                 *value;
                             }) {
            if (value) {
                push(*value);
            } else {
                lua_pushnil(lua);
            }
        } else if constexpr (requires {
                                 typename V::mapped_type;
                                 value.begin();
                                 value.end();
                             }) {
            lua_createtable(lua, 0, static_cast<int>(value.size()));
            for (auto const& [key, item] : value) {
                push(key);
                push(item);
                lua_rawset(lua, -3);
            }
        } else if constexpr (requires {
                                 typename V::value_type;
                                 value.begin();
                                 value.end();
                             }) {
            lua_createtable(lua, static_cast<int>(value.size()), 0);
            std::size_t index = 1;
            for (auto const& item : value) {
                push(item);
                lua_rawseti(lua, -2, static_cast<lua_Integer>(index++));
            }
        } else {
            LuaValue result;
            toLua(result, value);
            result.get().push();
        }
    }

    sol::object object_;
    sol::table cachedTable_;
    sol::table parent_;
    std::string key_;
    std::size_t index_{};
    std::unordered_set<std::string> const* allowedFields_{};
    bool disabled_{};
};

void
setLuaValueState(lua_State* state);

}  // namespace vibe::lua::detail
