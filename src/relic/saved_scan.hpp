#pragma once

#include "core/types.hpp"

#include <string>
#include <vector>

namespace vibe::relic {

/**
 * @brief The result of a scan, restored from a relic.
 */
struct SavedScan {
    /**
     * @brief The merged context.
     */
    Context context;

    /**
     * @brief The warnings the scan gave, in file order.
     */
    std::vector<std::string> warnings;
};

}  // namespace vibe::relic
