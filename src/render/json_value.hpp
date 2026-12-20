#pragma once

#include <inja/inja.hpp>

#include <initializer_list>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>

namespace vibe::serialization::detail {

// A small JSON value or reference. Returning references as values lets the
// shared schema use the same field and array operations as the Lua writer.
class JsonValue {
public:
    JsonValue() = default;
    JsonValue(JsonValue const&) = default;
    JsonValue(JsonValue&&) noexcept = default;

    explicit JsonValue(inja::json& target)
        : value_(&target)
    {
    }

    JsonValue(std::initializer_list<std::pair<std::string, JsonValue>> members)
    {
        get() = inja::json::object();
        for (auto const& [key, value] : members)
            get()[key] = value.get();
    }

    template <class T>
        requires(!std::same_as<std::remove_cvref_t<T>, JsonValue>)
    JsonValue(T const& value)
    {
        get() = value;
    }

    static JsonValue
    array()
    {
        JsonValue result;
        result.get() = inja::json::array();

        return result;
    }

    static JsonValue
    object()
    {
        JsonValue result;
        result.get() = inja::json::object();

        return result;
    }

    JsonValue&
    operator=(JsonValue const& value)
    {
        get() = value.get();
        return *this;
    }

    JsonValue&
    operator=(JsonValue&& value)
    {
        get() = std::move(value.get());
        return *this;
    }

    template <class T>
        requires(!std::same_as<std::remove_cvref_t<T>, JsonValue>)
    JsonValue&
    operator=(T const& value)
    {
        get() = value;
        return *this;
    }

    JsonValue
    operator[](std::string const& key)
    {
        return JsonValue(get()[key]);
    }
    JsonValue
    operator[](char const* key)
    {
        return JsonValue(get()[key]);
    }
    JsonValue
    operator[](std::string_view key)
    {
        return JsonValue(get()[std::string(key)]);
    }

    JsonValue
    emplaceBack(JsonValue value)
    {
        get().push_back(std::move(value.get()));
        return JsonValue(get().back());
    }

    JsonValue
    pushBack(JsonValue value)
    {
        return emplaceBack(std::move(value));
    }

    [[nodiscard]] bool
    contains(std::string const& key) const
    {
        return get().contains(key);
    }
    [[nodiscard]] inja::json&
    get()
    {
        return std::holds_alternative<inja::json*>(value_)
            ? *std::get<inja::json*>(value_)
            : std::get<inja::json>(value_);
    }
    [[nodiscard]] inja::json const&
    get() const
    {
        return std::holds_alternative<inja::json*>(value_)
            ? *std::get<inja::json*>(value_)
            : std::get<inja::json>(value_);
    }

private:
    std::variant<inja::json, inja::json*> value_;
};

}  // namespace vibe::serialization::detail
