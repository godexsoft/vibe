#pragma once

#include "core/types.hpp"

#include <optional>
#include <string_view>
#include <vector>

namespace ts {

class Node;

}  // namespace ts

namespace vibe::detail {

class ScopeManager;

void
collectVariable(
    ts::Node const& declaration,
    ts::Node const& declarator,
    std::string_view source,
    SourceRange location,
    std::optional<Document> const& doc,
    std::vector<TemplateParameter> const& templateParams,
    Context& context,
    ScopeManager const& scopes
);

}  // namespace vibe::detail
