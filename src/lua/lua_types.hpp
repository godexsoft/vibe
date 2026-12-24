#pragma once

#include <sol/forward.hpp>
#include <sol/object.hpp>

#include <expected>
#include <string>

namespace vibe::lua {

/**
 * @brief Class representing the result of a Lua operation.
 *
 * Encapsulates either a successful value or an error message.
 * @ingroup vibe_lua
 */
class LuaResult {
public:
    /**
     * @brief Constructs a successful LuaResult with a value.
     *
     * @param value The resulting Lua object
     */
    LuaResult(sol::state_view, sol::object&& value);

    /**
     * @brief Constructs a LuaResult representing an error.
     *
     * @param error The error message
     */
    LuaResult(sol::state_view /*lua*/, std::string&& error);

    /**
     * @brief Constructs a successful void LuaResult.
     *
     * @param lua The Lua state view
     */
    LuaResult(sol::state_view lua);

    /**
     * @brief Default constructor.
     */
    LuaResult();

    /**
     * @brief Deleted copy constructor.
     */
    LuaResult(LuaResult const&) = delete;

    /**
     * @brief Deleted copy assignment operator.
     */
    LuaResult&
    operator=(LuaResult const&) = delete;

    /**
     * @brief Default move constructor.
     */
    LuaResult(LuaResult&&) noexcept = default;

    /**
     * @brief Default move assignment operator.
     */
    LuaResult&
    operator=(LuaResult&&) noexcept = default;

    /**
     * @brief Checks if the result contains a value.
     *
     * @return True if the result contains a value, false otherwise
     */
    [[nodiscard]] bool
    hasValue() const noexcept;

    /**
     * @brief Checks if the result contains an error.
     *
     * @return True if the result contains an error, false otherwise
     */
    [[nodiscard]] bool
    hasError() const noexcept;

    /**
     * @brief Gets the value object.
     *
     * @return The value object
     */
    [[nodiscard]] sol::object const&
    valueObj() const;

    /**
     * @brief Gets the error string.
     *
     * @return The error string
     */
    [[nodiscard]] std::string const&
    errorStr() const;

    /**
     * @brief Checks if the result represents a void success.
     *
     * @return True if the result represents a void success, false otherwise
     */
    [[nodiscard]] bool
    isVoidSuccess() const noexcept;

private:
    std::expected<sol::object, std::string> data_;
    bool isVoidSuccess_ = false;
};

/**
 * @brief Registers all Lua types.
 *
 * @param lua The Lua state view to register types in
 */
void
registerAllLuaTypes(sol::state_view lua);

}  // namespace vibe::lua
