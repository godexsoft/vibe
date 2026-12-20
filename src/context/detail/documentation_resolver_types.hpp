#pragma once

#include <string_view>

namespace vibe::detail {

/**
 * @brief How far copy resolution has got with one document.
 */
enum class CopyState { Pending, Visiting, Resolved, Cyclic };

/**
 * @brief A document with copy directives, the scope its targets are looked up from, and its resolution state.
 */
struct CopyEntry {
    std::string_view scope;
    CopyState state{CopyState::Pending};
};

}  // namespace vibe::detail
