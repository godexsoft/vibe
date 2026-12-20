#pragma once

#include "core/string_view_type.hpp"

#include <strong_type/implicitly_convertible_to.hpp>
#include <strong_type/type.hpp>

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vibe::util {

/**
 * @brief The prefix of heading anchor ids; empty to omit anchors.
 */
using HeadingPrefix = core::StringViewType<struct heading_prefix_t>;

/**
 * @brief Markdown source to render.
 */
using MarkdownText = core::StringViewType<struct markdown_text_t, strong::implicitly_convertible_to<std::string_view>>;

/**
 * @brief Maps a link URL to its target, or to an empty string to keep it unchanged.
 */
using LinkResolver = strong::type<std::function<std::string(std::string_view)>, struct link_resolver_t>;

/**
 * @brief Maps an image URL to its target, or to an empty string to keep it unchanged.
 */
using ImageResolver = strong::type<std::function<std::string(std::string_view)>, struct image_resolver_t>;

/**
 * @brief Where a Markdown element appears, as 1-based lines and columns.
 */
struct MarkdownSpan {
    /**
     * @brief The first line.
     */
    std::size_t line;

    /**
     * @brief The first column.
     */
    std::size_t column;

    /**
     * @brief The last line.
     */
    std::size_t endLine;

    /**
     * @brief The last column, inclusive.
     */
    std::size_t endColumn;
};

/**
 * @brief The level 1 heading that opens a Markdown document.
 */
struct MarkdownTitle {
    /**
     * @brief The heading text.
     */
    std::string text;

    /**
     * @brief Where the heading appears.
     */
    MarkdownSpan span;
};

/**
 * @brief An image in a Markdown document.
 */
struct MarkdownImage {
    /**
     * @brief The image URL as written.
     */
    std::string url;

    /**
     * @brief Where the image appears.
     */
    MarkdownSpan span;
};

/**
 * @brief What Vibe reads from a Markdown document before rendering it.
 */
struct MarkdownContents {
    /**
     * @brief The title, if the document starts with a level 1 heading.
     */
    std::optional<MarkdownTitle> title;

    /**
     * @brief The images, in document order.
     */
    std::vector<MarkdownImage> images;
};

/**
 * @brief Reads the title and images of a Markdown document.
 *
 * @param text The Markdown source
 * @return The title and images
 */
MarkdownContents
inspectMarkdown(std::string_view text);

/**
 * @brief Normalizes a link fragment for comparison with heading ids.
 *
 * @param fragment The fragment without the leading `#`
 * @return The fragment with ASCII letters lowercased
 */
std::string
normalizeMarkdownFragment(std::string_view fragment);

/**
 * @brief Renders Markdown to HTML with tables, task lists, emoji shortcodes, and heading anchors.
 *
 * Headings are demoted by two levels to fit inside a page.
 *
 * @param text The Markdown source
 * @param headingPrefix The prefix of heading anchor ids; empty to omit anchors
 * @param resolveLink Maps a link URL to its target, or to an empty string to keep it unchanged
 * @param resolveImage Maps an image URL to its target, or to an empty string to keep it unchanged
 * @return The rendered HTML
 */
std::string
renderMarkdownToHtml(
    MarkdownText text,
    HeadingPrefix headingPrefix,
    LinkResolver const& resolveLink,
    ImageResolver const& resolveImage
);

}  // namespace vibe::util
