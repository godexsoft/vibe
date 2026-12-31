#pragma once

#include "relic/detail/fields.hpp"
#include "util/type_traits.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iterator>
#include <memory>
#include <ranges>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace vibe::relic::detail {

/**
 * @brief Restores values from the bytes that `Writer` produced.
 *
 * Members that read throw `std::runtime_error` when the bytes end early or hold an impossible size.
 */
class Reader {
public:
    /**
     * @brief Starts at the first byte.
     *
     * @param bytes The bytes to read; they must outlive this object
     */
    explicit Reader(std::string_view bytes)
        : bytes_(bytes)
    {
    }

    /**
     * @brief Reads a value of a type that may have no default constructor.
     *
     * @tparam T The type of the value
     * @return The value
     */
    template <class T>
    T
    make()
    {
        if constexpr (requires(T const& value) { value.value_of(); }) {
            using Underlying = std::remove_cvref_t<decltype(std::declval<T const&>().value_of())>;
            Underlying underlying{};
            read(underlying);
            return T{std::move(underlying)};
        } else {
            T value{};
            read(value);
            return value;
        }
    }

    /**
     * @brief Copies the next bytes as they are.
     *
     * @param destination Where to put them
     * @param count The number of bytes
     */
    void
    raw(void* destination, std::size_t count)
    {
        if (count > bytes_.size() - offset_)
            throw std::runtime_error(kTruncated);

        if (count != 0)
            std::memcpy(destination, bytes_.data() + offset_, count);

        offset_ += count;
    }

    /**
     * @brief Reads the next value.
     *
     * @tparam T The type of the value
     * @param value Receives the value
     */
    template <class T>
    void
    read(T& value)
    {
        if constexpr (std::is_same_v<T, bool>) {
            // A damaged byte must not get into a bool, which can only hold two values.
            std::uint8_t byte{};
            raw(&byte, sizeof(byte));
            if (byte > 1)
                throw std::runtime_error(kInvalidFlag);

            value = byte == 1;
        } else if constexpr (std::is_arithmetic_v<T> || std::is_enum_v<T>) {
            raw(&value, sizeof(value));
        } else if constexpr (std::is_same_v<T, std::string>) {
            std::uint64_t size{};
            read(size);
            if (size > bytes_.size() - offset_)
                throw std::runtime_error(kInvalidStringLength);

            value.assign(bytes_.data() + offset_, static_cast<std::size_t>(size));
            offset_ += static_cast<std::size_t>(size);
        } else if constexpr (std::is_same_v<T, std::filesystem::path>) {
            std::string path;
            read(path);
            value = std::filesystem::path(path);
        } else if constexpr (util::IsOptional<T>::value || util::IsShared<T>::value) {
            bool present{};
            read(present);
            if (!present) {
                value.reset();
            } else if constexpr (util::IsOptional<T>::value) {
                value.emplace();
                read(*value);
            } else {
                using Element = std::remove_const_t<typename T::element_type>;
                auto element = std::make_shared<Element>();
                read(*element);
                value = std::move(element);
            }
        } else if constexpr (util::IsVector<T>::value || util::IsMap<T>::value) {
            std::uint64_t size{};
            read(size);
            if (size > kMaxCollection || size > bytes_.size() - offset_)
                throw std::runtime_error(kInvalidCollectionLength);

            value.clear();
            if constexpr (util::IsVector<T>::value) {
                value.reserve(static_cast<std::size_t>(size));
                std::ranges::generate_n(std::back_inserter(value), static_cast<std::ptrdiff_t>(size), [this] {
                    return make<typename T::value_type>();
                });
            } else if (size != 0) {
                std::uint64_t buckets{};
                read(buckets);
                if (buckets > kMaxCollection)
                    throw std::runtime_error(kInvalidCollectionLength);

                std::vector<std::pair<typename T::key_type, typename T::mapped_type>> items(size);
                for (auto& [key, mapped] : items) {
                    read(key);
                    read(mapped);
                }

                // Standard libraries put new entries first, so inserting backwards into as many buckets keeps the
                // iteration order, and with it the output of spells that iterate the map.
                value.rehash(static_cast<std::size_t>(buckets));
                for (auto& [key, mapped] : items | std::views::reverse)
                    value.emplace(std::move(key), std::move(mapped));
            }
        } else if constexpr (requires { value.value_of(); }) {
            using Underlying = std::remove_cvref_t<decltype(value.value_of())>;
            Underlying underlying;
            read(underlying);
            value = T{std::move(underlying)};
        } else {
            visitFields(value, [this](auto&... fields) { (read(fields), ...); });
        }
    }

    /**
     * @brief Whether all bytes have been read.
     *
     * @return Whether nothing is left
     */
    [[nodiscard]] bool
    isFinished() const
    {
        return offset_ == bytes_.size();
    }

private:
    static constexpr std::uint64_t kMaxCollection = 10'000'000;
    static constexpr auto kTruncated = "Truncated relic context";
    static constexpr auto kInvalidFlag = "Invalid relic flag";
    static constexpr auto kInvalidStringLength = "Invalid relic string length";
    static constexpr auto kInvalidCollectionLength = "Invalid relic collection length";

    std::string_view bytes_;
    std::size_t offset_{};
};

}  // namespace vibe::relic::detail
