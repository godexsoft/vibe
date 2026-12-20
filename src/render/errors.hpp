#pragma once

/**
 * @brief Shared error messages for report rendering.
 *
 * Defines messages used by the template engine and its callers.
 */
namespace vibe::render {  // NOLINT(modernize-concat-nested-namespaces): Document both scopes.

/**
 * @brief Diagnostics shared by the template engine and Lua bindings.
 *
 * Defines error text for failures encountered while rendering a template string.
 */
namespace errors {

/**
 * @brief Prefix for template rendering error messages.
 */
inline constexpr auto kRenderTemplateError = "Error rendering template string: ";

/**
 * @brief Message for an unknown template rendering failure.
 */
inline constexpr auto kUnknownRenderError = "Unknown error rendering template string";

}  // namespace errors
}  // namespace vibe::render
