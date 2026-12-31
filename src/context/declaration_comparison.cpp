#include "context/declaration_comparison.hpp"

#include "core/fields.hpp"
#include "core/types.hpp"
#include "util/type_traits.hpp"

#include <algorithm>
#include <concepts>

namespace vibe {
namespace {

template <class T>
constexpr bool kIsIgnored = std::same_as<T, SourceRange>
    || std::same_as<T, Comment>
    || std::same_as<T, CallReference>
    || std::same_as<T, CompileTimeConstruct>;

template <class T>
bool
isSame(T const& lhs, T const& rhs)
{
    if constexpr (kIsIgnored<T>) {
        return true;
    } else if constexpr (util::IsVector<T>::value) {
        // The number of ignored values does not count either.
        return kIsIgnored<typename T::value_type>
            || std::ranges::equal(lhs, rhs, [](auto const& left, auto const& right) { return isSame(left, right); });
    } else if constexpr (util::IsOptional<T>::value) {
        if (kIsIgnored<typename T::value_type>)
            return true;

        return lhs.has_value() == rhs.has_value() && (!lhs.has_value() || isSame(*lhs, *rhs));
    } else if constexpr (util::IsShared<T>::value) {
        return lhs == rhs || (lhs != nullptr && rhs != nullptr && isSame(*lhs, *rhs));
    } else if constexpr (util::IsMap<T>::value) {
        return lhs.size() == rhs.size() && std::ranges::all_of(lhs, [&](auto const& entry) {
                   auto const found = rhs.find(entry.first);
                   return found != rhs.end() && isSame(entry.second, found->second);
               });
    } else if constexpr (requires { core::visitFields(lhs, [](auto const&...) {}); }) {
        auto isEqual = true;
        core::visitFields(lhs, [&](auto const&... left) {
            core::visitFields(rhs, [&](auto const&... right) { isEqual = (isSame(left, right) && ...); });
        });

        return isEqual;
    } else {
        return lhs == rhs;
    }
}

}  // namespace

bool
hasSameDeclarations(Context const& lhs, Context const& rhs)
{
    return isSame(lhs, rhs);
}

}  // namespace vibe
