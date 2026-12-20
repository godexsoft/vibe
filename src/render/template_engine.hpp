#pragma once

#include "core/types.hpp"

#include <inja/inja.hpp>

#include <expected>
#include <string>
#include <unordered_map>

namespace vibe {

/**
 * @brief Renders Inja templates with the Vibe template callbacks registered.
 *
 * @code{.cpp}
 * // vibe: compile
 * vibe::TemplateEngine engine;
 * [[maybe_unused]] auto document = engine.renderString(
 *     vibe::TemplateText{"Hello, {{ name }}!"}, inja::json{{"name", "Ada"}}
 * ).value();
 * @endcode
 *
 * @ingroup vibe_templates
 */
class TemplateEngine {
public:
    /**
     * @brief Creates an engine with the Vibe callbacks registered.
     */
    TemplateEngine();

    /**
     * @brief Parses and renders a template file.
     *
     * @param templateFile The template to render
     * @param data The template data
     * @return The rendered document, or why parsing or rendering failed
     */
    std::expected<RenderedDocument, std::string>
    render(TemplateFile const& templateFile, inja::json const& data);

    /**
     * @brief Renders a template file, parsing it only the first time this engine renders it.
     *
     * @param templateFile The template to render
     * @param data The template data
     * @return The rendered document, or why parsing or rendering failed
     */
    std::expected<RenderedDocument, std::string>
    renderCached(TemplateFile const& templateFile, inja::json const& data);

    /**
     * @brief Parses and renders template source text.
     *
     * @param templateString The template source
     * @param data The template data
     * @return The rendered document, or why parsing or rendering failed
     */
    std::expected<RenderedDocument, std::string>
    renderString(TemplateText const& templateString, inja::json const& data);

private:
    inja::Environment env_;
    std::unordered_map<std::string, inja::Template> cachedTemplates_;

    void
    setupSplitCallback();
    void
    setupMatchesCallback();
    void
    setupContainsCallback();
    void
    setupStartsWithCallback();
};

/**
 * @brief Renders template source text with a new engine.
 *
 * @param text The template source
 * @param data The template data
 * @return The rendered document, or why parsing or rendering failed
 * @ingroup vibe_templates
 */
std::expected<RenderedDocument, std::string>
renderTemplateText(TemplateText const& text, inja::json const& data);

}  // namespace vibe
