#pragma once

#include <sol/forward.hpp>
#include <sol/object.hpp>
#include <sol/state_view.hpp>

#include <cstdint>
#include <expected>
#include <string>
#include <variant>
#include <vector>

namespace vibe::lua::detail {

struct PlainValue;

/**
 * @brief A Lua table as plain data: its keys and values in iteration order.
 */
struct PlainTable {
    /**
     * @brief The keys.
     */
    std::vector<PlainValue> keys;

    /**
     * @brief The values, one for each key.
     */
    std::vector<PlainValue> values;
};

/**
 * @brief A Lua value that holds no state of its own, so it can be copied from one Lua state into another.
 */
struct PlainValue {
    /**
     * @brief Nil, a boolean, an integer, a float, a string, or a table of plain values.
     */
    std::variant<std::monostate, bool, std::int64_t, double, std::string, PlainTable> value;
};

/**
 * @brief Copies a Lua value out of its state.
 *
 * @param object The value: nil, a boolean, a number, a string, or a table of these
 * @return The copy, or why the value is not plain data, such as a userdata, a function, or a cycle
 */
std::expected<PlainValue, std::string>
toPlain(sol::object const& object);

/**
 * @brief Builds a Lua value from plain data.
 *
 * @param lua The state that receives the value
 * @param value The value
 * @return The value in @p lua
 */
sol::object
fromPlain(sol::state_view lua, PlainValue const& value);

}  // namespace vibe::lua::detail
