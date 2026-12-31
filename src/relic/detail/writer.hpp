#pragma once

#include "relic/detail/fields.hpp"
#include "util/type_traits.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <type_traits>
#include <utility>

namespace vibe::relic::detail {

/**
 * @brief Writes values to a string of bytes, for `Reader` to restore.
 */
class Writer {
public:
    /**
     * @brief Appends bytes as they are.
     *
     * @param source The first byte
     * @param count The number of bytes
     */
    void
    raw(void const* source, std::size_t count)
    {
        if (count == 0)
            return;

        bytes_.append(static_cast<char const*>(source), count);
    }

    /**
     * @brief Appends a value; containers and aggregates are written element by element.
     *
     * @tparam T The type of the value
     * @param value The value to append
     */
    template <class T>
    void
    write(T const& value)
    {
        if constexpr (std::is_arithmetic_v<T> || std::is_enum_v<T>) {
            raw(&value, sizeof(value));
        } else if constexpr (std::is_same_v<T, std::string>) {
            write(static_cast<std::uint64_t>(value.size()));
            raw(value.data(), value.size());
        } else if constexpr (std::is_same_v<T, std::filesystem::path>) {
            write(value.generic_string());
        } else if constexpr (util::IsOptional<T>::value) {
            write(value.has_value());
            if (value)
                write(*value);
        } else if constexpr (util::IsShared<T>::value) {
            write(static_cast<bool>(value));
            if (value)
                write(*value);
        } else if constexpr (util::IsVector<T>::value || util::IsMap<T>::value) {
            write(static_cast<std::uint64_t>(value.size()));
            if constexpr (util::IsMap<T>::value) {
                if (!value.empty())
                    write(static_cast<std::uint64_t>(value.bucket_count()));
            }

            for (auto const& item : value) {
                if constexpr (util::IsMap<T>::value) {
                    write(item.first);
                    write(item.second);
                } else {
                    write(item);
                }
            }
        } else if constexpr (requires { value.value_of(); }) {
            write(value.value_of());
        } else {
            visitFields(value, [this](auto const&... fields) { (write(fields), ...); });
        }
    }

    /**
     * @brief Appends the elements of a range the way a vector of them is written.
     *
     * @tparam T The type of the elements
     * @param items The elements to append
     */
    template <class T>
    void
    writeItems(std::span<T const> items)
    {
        write(static_cast<std::uint64_t>(items.size()));
        for (auto const& item : items)
            write(item);
    }

    /**
     * @brief Hands over the bytes written so far.
     *
     * @return The bytes; the writer must not be used afterwards
     */
    std::string
    take()
    {
        return std::move(bytes_);
    }

private:
    std::string bytes_;
};

}  // namespace vibe::relic::detail
