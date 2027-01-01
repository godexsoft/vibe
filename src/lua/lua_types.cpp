#include "lua/lua_types.hpp"

#include "lua/detail/treesitter_bindings.hpp"

#include <lauxlib.h>
#include <lua.h>
#include <sol/error.hpp>
#include <sol/function.hpp>
#include <sol/protected_function_result.hpp>
#include <sol/state_view.hpp>
#include <sol/usertype.hpp>
#include <spdlog/spdlog.h>

#include <format>
#include <string>
#include <utility>

namespace {

constexpr auto kUsertypeExistsLog = "Usertype '{}' already registered.";
constexpr auto kRegisteringResultLog = "Registering generic usertype '{}'";
constexpr auto kHasValueMethod = "has_value";
constexpr auto kHasErrorMethod = "has_error";  // P3798 <3
constexpr auto kValueMethod = "value";
constexpr auto kVoidValueError = "attempt to call 'value' on a void success Result";
constexpr auto kErrorMethod = "error";
constexpr auto kSuccessfulErrorAccess = "attempt to call 'error' on a success Result";
constexpr auto kEmptyString = "";
constexpr auto kVoidResultString = "Result(value: void)";
constexpr auto kToStringFunction = "tostring";
constexpr auto kValueResultPrefix = "Result(value: ";
constexpr auto kValueResultSuffix = ")";
constexpr auto kUnstringableResult = "Result(value: <unstringable>)";
constexpr auto kErrorResultPrefix = "Result(error: \"";
constexpr auto kErrorResultSuffix = "\")";
constexpr auto kRegisteredResultLog = "Registered generic usertype '{}' using direct method listing";
constexpr auto kDefaultResultError = "Default constructed LuaResult (error state)";

void
registerLuaResultType(sol::state_view lua)
{
    static constexpr auto kSl = "Sl";

    constexpr auto kResultTypeName = "Result";

    if (lua[kResultTypeName].valid()) {
        spdlog::debug(kUsertypeExistsLog, kResultTypeName);
        return;
    }

    spdlog::debug(kRegisteringResultLog, kResultTypeName);

    lua.new_usertype<vibe::lua::LuaResult>(
        kResultTypeName,
        sol::no_constructor,
        kHasValueMethod,
        &vibe::lua::LuaResult::hasValue,
        kHasErrorMethod,
        &vibe::lua::LuaResult::hasError,
        kValueMethod,
        [](vibe::lua::LuaResult const& self, sol::this_state state) -> sol::object {
            if (self.hasValue()) {
                if (self.isVoidSuccess()) {
                    sol::state_view const luaState(state);
                    luaL_error(luaState, kVoidValueError);
                    return sol::make_object(luaState, sol::lua_nil);
                }

                return self.valueObj();
            }

            // Raise the failure itself, located like Lua's error(), so a spell can call value() directly.
            lua_Debug caller{};
            auto const located =
                lua_getstack(state, 1, &caller) != 0 && lua_getinfo(state, kSl, &caller) != 0 && caller.currentline > 0;
            throw sol::error(
                sol::detail::direct_error,
                located
                    ? std::format(
                          "{}:{}: {}", static_cast<char const*>(caller.short_src), caller.currentline, self.errorStr()
                      )
                    : self.errorStr()
            );
        },
        kErrorMethod,
        [](vibe::lua::LuaResult const& self, sol::this_state state) -> std::string {
            if (self.hasError())
                return self.errorStr();

            sol::state_view const luaState(state);
            luaL_error(luaState, kSuccessfulErrorAccess);

            return kEmptyString;
        },
        sol::meta_function::to_string,
        [](vibe::lua::LuaResult const& self) -> std::string {
            if (self.hasValue()) {
                if (self.isVoidSuccess())
                    return kVoidResultString;

                sol::state_view state = self.valueObj().lua_state();
                sol::function const ts = state[kToStringFunction];
                sol::protected_function_result const pfr = ts(self.valueObj());
                if (pfr.valid())
                    return kValueResultPrefix + pfr.get<std::string>() + kValueResultSuffix;

                return kUnstringableResult;
            }

            return kErrorResultPrefix + self.errorStr() + kErrorResultSuffix;
        }
    );
    spdlog::debug(kRegisteredResultLog, kResultTypeName);
}

}  // namespace

namespace vibe::lua {

LuaResult::LuaResult(sol::state_view, sol::object&& value)
    : data_(std::move(value))
{
    if (data_.has_value()) {
        sol::object const& obj = data_.value();
        if (obj.is<bool>() && obj.as<bool>())
            isVoidSuccess_ = true;
    }
}

LuaResult::LuaResult(sol::state_view /*lua*/, std::string&& error)
    : data_(std::unexpected(std::move(error)))
{
}

LuaResult::LuaResult(sol::state_view lua)
    : data_(sol::make_object(lua, true))
    , isVoidSuccess_(true)
{
}

LuaResult::LuaResult()
    : data_(std::unexpected(kDefaultResultError))
{
}

bool
LuaResult::hasValue() const noexcept
{
    return data_.has_value();
}

bool
LuaResult::hasError() const noexcept
{
    return not data_.has_value();
}

sol::object const&
LuaResult::valueObj() const
{
    return data_.value();
}

std::string const&
LuaResult::errorStr() const
{
    return data_.error();
}

bool
LuaResult::isVoidSuccess() const noexcept
{
    return isVoidSuccess_;
}

void
registerAllLuaTypes(sol::state_view lua)
{
    detail::registerTreeSitterTypes(lua);
    registerLuaResultType(lua);
}

}  // namespace vibe::lua
