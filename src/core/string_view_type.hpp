#pragma once

#include <strong_type/type.hpp>

#include <string>
#include <string_view>

namespace vibe::core {

/**
 * @brief A strong type over `std::string_view` that cannot be built from a temporary `std::string`.
 *
 * strong_type converts its argument through a by-value copy, so a view built from an rvalue `std::string`
 * would refer to that copy after it is destroyed, even while the caller's temporary is still alive.
 * Bind such a string to a name first.
 *
 * @tparam Tag The tag that makes the type distinct
 * @tparam Modifiers strong_type modifiers, such as `strong::equality_with<std::string_view>`
 */
template <typename Tag, typename... Modifiers>
class StringViewType : public strong::type<std::string_view, Tag, Modifiers...> {
public:
    using strong::type<std::string_view, Tag, Modifiers...>::type;

    explicit StringViewType(std::string&&) = delete;
    explicit StringViewType(std::string const&&) = delete;
};

}  // namespace vibe::core
