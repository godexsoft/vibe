#pragma once

#include <expected>
#include <string>
#include <string_view>
namespace ts {

class Node;

}  // namespace ts

namespace vibe {

struct Context;

}  // namespace vibe

/**
 * @brief Implementation of the C++ scanner commands and scope handling.
 *
 * Interprets syntax nodes and associates declarations and documentation comments with their enclosing scopes.
 */
namespace vibe::detail {

class ScopeManager;

/**
 * @brief Scans one kind of syntax node into the context; the scanner dispatches each node by its type.
 */
class ScannerCommand {
public:
    virtual ~ScannerCommand() = default;

    virtual std::expected<void, std::string>
    execute(ts::Node const& node, std::string_view source, Context& ctx, ScopeManager& scopeManager) const = 0;
};

}  // namespace vibe::detail
