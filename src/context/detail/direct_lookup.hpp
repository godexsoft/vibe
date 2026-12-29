#pragma once

#include "context/symbol_resolver.hpp"
#include "core/types.hpp"

#include <filesystem>
#include <optional>
#include <string_view>

namespace vibe::symbol_resolution::detail {

/**
 * @brief Finds a declaration by name in a scope and the scopes around it, without following bindings.
 *
 * @param index The declared names
 * @param selector The name to find
 * @param scope The scope to start from
 * @param file The file whose own macro or variable is chosen when several share the name; empty for none
 * @param kind The kind of declaration to find, or any
 * @param signature The signature to match, if any
 * @param preferRecordName Whether a record wins over its constructors
 * @return The declaration, or why there is not exactly one
 */
Match
findNamedDirect(
    TargetIndex const& index,
    std::string_view selector,
    std::string_view scope,
    std::filesystem::path const& file,
    std::optional<DocumentationTarget> kind,
    std::optional<Function> const& signature,
    bool preferRecordName
);

}  // namespace vibe::symbol_resolution::detail
