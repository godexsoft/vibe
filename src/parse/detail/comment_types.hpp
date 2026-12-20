#pragma once

namespace vibe::detail {

/**
 * @brief Whether a doc comment opens or closes a member group with `@{` or `@}`.
 */
enum class GroupMarker { None, Open, Close };

}  // namespace vibe::detail
