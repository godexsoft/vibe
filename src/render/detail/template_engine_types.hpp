#pragma once

#include <inja/inja.hpp>

#include <string>
#include <unordered_map>

namespace vibe::detail {

/**
 * @brief Bundled fragment templates, parsed once per thread and kept with the environment that parsed them.
 */
struct FragmentLibrary {
    inja::Environment environment;
    std::unordered_map<std::string, inja::Template> templates;
};

/**
 * @brief Kinds of inline markup placed into documentation text at their offsets.
 */
enum class MarkupKind { Anchor, Image, Code };

}  // namespace vibe::detail
