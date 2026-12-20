#pragma once

#include "core/types.hpp"

/**
 * @brief Links explicit specializations and instantiations of function templates and of class template members to
 * their templates.
 */
namespace vibe::specializations {

/**
 * @brief Records, for each explicit specialization or instantiation in a context, the identity key of its template.
 *
 * Explicit instantiations, including `extern template` declarations, are linked the same way as specializations.
 * `template <> void Box<char>::put(char)` specializes the member `Box::put(T)` with `T = char`, and
 * `template <> char const* max(char const*, char const*)` specializes `template <class T> T max(T, T)`.
 * Arguments come from the owner's template-id, from explicit arguments such as `f<int>`, or are deduced
 * from the parameter types. A specialization is linked only when exactly one template matches it.
 *
 * @param context The context to update; its callables must already have identity keys
 */
void
link(Context& context);

}  // namespace vibe::specializations
