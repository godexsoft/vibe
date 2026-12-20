#pragma once

#include "parse/detail/scanner_command.hpp"

#include <string>
#include <string_view>

namespace vibe::detail {

/**
 * @brief Scans an `#include` directive.
 */
class IncludeCommand : public ScannerCommand {
public:
    std::expected<void, std::string>
    execute(ts::Node const& node, std::string_view source, Context& ctx, ScopeManager& scopeManager) const override;
};

}  // namespace vibe::detail
