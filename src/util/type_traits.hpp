#pragma once

#include <memory>
#include <optional>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace vibe::util {

/**
 * @brief Whether a type is a `std::optional`; false for all others.
 *
 * @tparam T The type to test
 */
template <class T>
struct IsOptional : std::false_type {};

/**
 * @brief Recognizes `std::optional`.
 *
 * @tparam T The type of the value
 */
template <class T>
struct IsOptional<std::optional<T>> : std::true_type {};

/**
 * @brief Whether a type is a `std::vector`; false for all others.
 *
 * @tparam T The type to test
 */
template <class T>
struct IsVector : std::false_type {};

/**
 * @brief Recognizes `std::vector`.
 *
 * @tparam T The type of the elements
 * @tparam A The allocator
 */
template <class T, class A>
struct IsVector<std::vector<T, A>> : std::true_type {};

/**
 * @brief Whether a type is a `std::unordered_map`; false for all others.
 *
 * @tparam T The type to test
 */
template <class T>
struct IsMap : std::false_type {};

/**
 * @brief Recognizes `std::unordered_map`.
 *
 * @tparam K The type of the keys
 * @tparam V The type of the values
 * @tparam H The hash function
 * @tparam E The key comparison
 * @tparam A The allocator
 */
template <class K, class V, class H, class E, class A>
struct IsMap<std::unordered_map<K, V, H, E, A>> : std::true_type {};

/**
 * @brief Whether a type is a `std::shared_ptr`; false for all others.
 *
 * @tparam T The type to test
 */
template <class T>
struct IsShared : std::false_type {};

/**
 * @brief Recognizes `std::shared_ptr`.
 *
 * @tparam T The type of the object
 */
template <class T>
struct IsShared<std::shared_ptr<T>> : std::true_type {};

}  // namespace vibe::util
