#pragma once

#include "analysis/type_ref.hpp"

#include <string>
#include <vector>

namespace vibe::specializations::detail {

/**
 * @brief What an explicit specialization names: its template's owner and name, and the arguments written on them.
 */
struct SpecializedName {
    /**
     * @brief The owner without template arguments, such as `::api::Box` for `::api::Box<char>`.
     */
    std::string owner;

    /**
     * @brief The unqualified name without explicit arguments, such as `emplace` for `emplace<long>`.
     */
    std::string name;

    /**
     * @brief Arguments written on the owner's components, outermost first.
     */
    std::vector<analysis::TypeRef> classArgs;

    /**
     * @brief Arguments written on the name itself.
     */
    std::vector<analysis::TypeRef> explicitArgs;
};

}  // namespace vibe::specializations::detail
