#pragma once

#include <string>
#include <string_view>

namespace vibe::render {

/**
 * @brief Escapes text for HTML element content and attribute values.
 *
 * @param text The text to escape
 * @return The text with `&`, `<`, `>`, and quotes replaced by entities
 *
 * @code{.cpp}
 * // vibe: compile
 * [[maybe_unused]] auto safeText = vibe::render::escapeHtml("<api name=\"A&B\">");
 * @endcode
 */
std::string
escapeHtml(std::string_view text);

}  // namespace vibe::render
