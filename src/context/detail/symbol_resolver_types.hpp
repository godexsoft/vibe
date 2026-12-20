#pragma once

#include "core/types.hpp"

#include <optional>
#include <string>

namespace vibe::symbol_resolution::detail {

/**
 * @brief A selector rewritten to name a scanned record instead of a class template specialization.
 */
struct TemplateOwnerSelector {
    /**
     * @brief The rewritten selector.
     */
    std::string selector;

    /**
     * @brief The signature, with the owner's template parameters recorded.
     */
    std::optional<Function> signature;
};

}  // namespace vibe::symbol_resolution::detail
