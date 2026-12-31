#pragma once

#include "core/types.hpp"
#include "util/treesitter.hpp"

#include <expected>
#include <filesystem>
#include <string>

namespace vibe::parse::detail {

/**
 * @brief Whether a file is an authored page rather than C++ source.
 *
 * @param path The file
 * @return Whether it has the extension of a Markdown file
 */
bool
isMarkdown(std::filesystem::path const& path);

/**
 * @brief Extracts the entities of one source, or the page of a Markdown file.
 *
 * @param source The source text
 * @param path The file the source was read from, or empty
 * @param resolution Whether to resolve documentation now or leave it for after merging
 * @param tree The tree already parsed from the source, or null to parse it here
 * @param markdownRoot The base directory for Markdown page IDs; empty uses the working directory
 * @return The extracted context, or a description of the failure
 */
std::expected<Context, std::string>
extractContext(
    SourceText source,
    std::filesystem::path const& path,
    DocumentationResolution resolution,
    ts::Tree const* tree,
    std::filesystem::path const& markdownRoot = {}
);

}  // namespace vibe::parse::detail
