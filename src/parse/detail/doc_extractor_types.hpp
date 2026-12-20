#pragma once

#include "util/treesitter_node.hpp"

#include <cstddef>
#include <string>
#include <string_view>

namespace vibe::parse::detail {

/**
 * @brief The target and label of a reference command, and how many bytes of its arguments the reference spans.
 */
struct ReferenceSpelling {
    std::string_view target;
    std::string_view label;
    std::size_t length;
    bool hasExplicitLabel;
};

/**
 * @brief Normalized text captured from a comment node, with the raw source slice it came from.
 */
struct CapturedText {
    std::string text;
    std::string_view raw;
    ts::Node node;
};

}  // namespace vibe::parse::detail
