#pragma once

#include "core/types.hpp"

namespace vibe {

/**
 * @brief Whether two contexts declare and document the same.
 *
 * Locations, plain comments, and what function bodies call do not count. When only these differ, an answer about
 * another file is the same with both contexts.
 *
 * @param lhs One context
 * @param rhs The other context
 * @return Whether everything else is equal
 */
bool
hasSameDeclarations(Context const& lhs, Context const& rhs);

}  // namespace vibe
