#pragma once

#include "core/types.hpp"

#include <string>
#include <vector>

namespace vibe::detail {

/**
 * Access and virtual apply to one base each, so both reset at every comma.
 */
struct BaseScan {
    std::string defaultAccess;
    std::string access;
    bool isVirtual{};
    std::vector<BaseClass> bases;
};

}  // namespace vibe::detail
