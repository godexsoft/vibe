#pragma once

#include "sample.hpp"

#include <array>
#include <concepts>
#include <cstddef>
#include <functional>
#include <tuple>
#include <utility>

/** @file
 * @brief A constrained tuple algorithm with a deduced result type.
 */

/** @brief Compile-time tuple algorithms for the sample API. */
namespace sample::meta {

/** @brief A callable that projects an item into a counter value.
 * @tparam Projection Callable type.
 * @tparam Item Tuple element type.
 */
template <typename Projection, typename Item>
concept ValueProjection = requires(Projection& projection, Item const& item) {
    { std::invoke(projection, item) } -> std::convertible_to<Value>;
};

/** @brief The result of an applicable projection.
 * @tparam Projection Callable used for the projection.
 * @tparam Item Input item type.
 */
template <typename Projection, typename Item>
    requires ValueProjection<Projection, Item>
struct ProjectionResult {
    using value_type = std::invoke_result_t<Projection&, Item const&>;

    /** @brief The projected value. */
    value_type value;
};

/** @brief Project a heterogeneous tuple and sum the results.
 *
 * The non-type template argument limits tuple size at compile time. The
 * requirement checks every element against the same projection, and the
 * returned pair keeps both the projected array and its sum. The return type
 * is deduced from the pair created inside the indexed generic lambda.
 *
 * @tparam MaxItems Maximum accepted tuple size.
 * @tparam Projection Callable applied to each tuple element.
 * @tparam Items Types stored in the tuple.
 * @param items Heterogeneous values to project.
 * @param projection Callable producing a counter value for every item.
 * @return A pair of projected values and their sum.
 * @code{.cpp}
 * // vibe: compile
 * constexpr auto result = sample::meta::projectAndSum<4>(
 *     std::tuple{1, 2L, 3u},
 *     [](auto value) { return static_cast<sample::Value>(value * 2); });
 * static_assert(result.second == 12);
 * @endcode
 */
template <std::size_t MaxItems, typename Projection, typename... Items>
    requires(
        MaxItems > 0
        && sizeof...(Items) > 0
        && sizeof...(Items) <= MaxItems
        && (ValueProjection<Projection, Items> && ...)
    )
[[nodiscard]] constexpr auto
projectAndSum(std::tuple<Items...> const& items, Projection&& projection)
{
    return [&]<std::size_t... Indices>(std::index_sequence<Indices...>) {
        std::array<Value, sizeof...(Indices)> values{
            static_cast<Value>(std::invoke(projection, std::get<Indices>(items)))...
        };
        return std::pair{values, (Value{} + ... + values[Indices])};
    }(std::index_sequence_for<Items...>{});
}

}  // namespace sample::meta
