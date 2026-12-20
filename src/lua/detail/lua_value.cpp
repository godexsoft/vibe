#include "lua/detail/lua_value.hpp"

#include <lua.h>

#include <cstddef>
#include <initializer_list>
#include <utility>

namespace vibe::lua::detail {
namespace {

thread_local lua_State* gCurrentState{};

}  // namespace

void
setLuaValueState(lua_State* state)
{
    gCurrentState = state;
}
lua_State*
luaValueState()
{
    return gCurrentState;
}

LuaValue::LuaValue() = default;
LuaValue::LuaValue(LuaValue const& other)
    : object_(other.get())
    , parent_(other.parent_)
    , key_(other.key_)
    , index_(other.index_)
    , allowedFields_(other.allowedFields_)
    , disabled_(other.disabled_)
{
}
LuaValue::LuaValue(sol::table parent, std::string key)
    : parent_(std::move(parent))
    , key_(std::move(key))
{
}
LuaValue::LuaValue(sol::table parent, std::size_t index)
    : parent_(std::move(parent))
    , index_(index)
{
}
LuaValue::LuaValue(std::initializer_list<std::pair<std::string, LuaValue>> members)
    : LuaValue()
{
    *this = members;
}
LuaValue
LuaValue::array()
{
    LuaValue value;
    value.assign(sol::make_object(sol::state_view(gCurrentState), sol::state_view(gCurrentState).create_table()));

    return value;
}
LuaValue
LuaValue::object()
{
    return array();
}

sol::object
LuaValue::get() const
{
    if (disabled_)
        return sol::make_object(sol::state_view(gCurrentState), sol::lua_nil);

    if (parent_.valid()) {
        if (index_ != 0u)
            return parent_[index_];

        return parent_[key_];
    }

    return object_.valid() ? object_ : sol::make_object(sol::state_view(gCurrentState), sol::lua_nil);
}
void
LuaValue::assign(sol::object value)
{
    if (disabled_)
        return;

    value.push();
    assignTop();
}
void
LuaValue::assignTop()
{
    auto* lua = gCurrentState;
    cachedTable_ = {};
    if (parent_.valid()) {
        parent_.push();
        lua_insert(lua, -2);
        if (index_ != 0u) {
            lua_rawseti(lua, -2, static_cast<lua_Integer>(index_));
        } else {
            lua_pushlstring(lua, key_.data(), key_.size());
            lua_insert(lua, -2);
            lua_rawset(lua, -3);
        }

        lua_pop(lua, 1);
    } else {
        object_ = sol::object(lua, -1);
        lua_pop(lua, 1);
    }
}
sol::table
LuaValue::table()
{
    if (cachedTable_.valid())
        return cachedTable_;

    auto const value = get();
    if (value.is<sol::table>()) {
        cachedTable_ = value.as<sol::table>();
        return cachedTable_;
    }

    constexpr int kInitialTableCapacity = 16;
    auto result = sol::state_view(gCurrentState).create_table(0, kInitialTableCapacity);
    assign(sol::make_object(sol::state_view(gCurrentState), result));
    cachedTable_ = result;

    return result;
}
LuaValue&
LuaValue::operator=(LuaValue const& value)
{
    if (this == &value || disabled_)
        return *this;

    assign(value.get());

    return *this;
}
LuaValue&
LuaValue::operator=(LuaValue&& value)
{
    if (!disabled_)
        assign(value.get());

    return *this;
}
LuaValue&
LuaValue::operator=(std::initializer_list<std::pair<std::string, LuaValue>> members)
{
    if (disabled_)
        return *this;

    auto result = sol::state_view(gCurrentState).create_table(0, static_cast<int>(members.size()));
    for (auto const& [key, value] : members) {
        if ((allowedFields_ == nullptr) || allowedFields_->contains(key))
            result[key] = value.get();
    }

    assign(sol::make_object(sol::state_view(gCurrentState), result));

    return *this;
}
LuaValue
LuaValue::operator[](std::string const& key)
{
    if ((allowedFields_ != nullptr) && !allowedFields_->contains(key)) {
        LuaValue discarded;
        discarded.disabled_ = true;
        return discarded;
    }

    return LuaValue(table(), key);
}
LuaValue
LuaValue::pushBack(LuaValue value)
{
    if (disabled_) {
        LuaValue discarded;
        discarded.disabled_ = true;
        return discarded;
    }

    auto target = table();
    std::size_t const index = target.size() + 1;
    target[index] = value.get();

    return LuaValue(target, index);
}

}  // namespace vibe::lua::detail
