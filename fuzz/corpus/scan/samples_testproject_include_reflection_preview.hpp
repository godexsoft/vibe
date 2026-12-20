#pragma once

#include "showcase.hpp"

#include <meta>
#include <tuple>

/** @file
 * @brief C++26 reflection and expansion syntax for documentation previews.
 *
 * This header is scanned by Vibe but is not part of the C++20 sample build.
 */

/** @brief Preview of the C++26 reflection API. */
namespace sample::reflection {

/** @brief Visit the non-static data members of a value.
 *
 * The type reflection identifies the members of @p T. The expansion statement
 * visits each reflected member, and the expression splice reads its value.
 *
 * @tparam T Type whose members are visited.
 * @tparam Visitor Callable accepting a member name and value.
 * @param object Value to inspect.
 * @param visitor Called once for each data member.
 */
template <class T, class Visitor>
void
visitMembers(T const& object, Visitor&& visitor)
{
    using ReflectedType = [:^^T:];

    constexpr auto access = std::meta::access_context::current();
    template for (constexpr auto member : std::define_static_array(std::meta::nonstatic_data_members_of(^^T, access)))
    {
        visitor(std::meta::identifier_of(member), object.[:member:]);
    }
}

/** @brief Reflect a concrete sample type so its documentation can show a reverse link.
 * @return Reflection of @ref sample::showcase::Pair.
 */
consteval std::meta::info
pairInfo()
{
    return ^^sample::showcase::Pair;
}

/** @brief Apply a visitor to each element of a heterogeneous tuple.
 *
 * This expansion needs no reflection; its body is repeated for each tuple
 * element at compile time.
 *
 * @tparam Items Tuple element types.
 * @tparam Visitor Callable accepting each element.
 * @param items Tuple to expand.
 * @param visitor Called for each element.
 */
template <class... Items, class Visitor>
void
visitTuple(std::tuple<Items...> const& items, Visitor&& visitor)
{
    template for (auto const& item : items)
    {
        visitor(item);
    }
}

}  // namespace sample::reflection
