#pragma once

#include "parse/detail/scanner_command.hpp"

#include <string>
#include <string_view>

namespace vibe::detail {

/**
 * @brief Scans an alias declaration or typedef.
 */
class TypeAliasCommand : public ScannerCommand {
public:
    std::expected<void, std::string>
    execute(ts::Node const& node, std::string_view source, Context& ctx, ScopeManager& scopes) const override;
};

}  // namespace vibe::detail
