#pragma once

#include "core/types.hpp"
#include "parse/detail/scanner_command.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace vibe::detail {

std::optional<Function>
parseFunctionSelector(std::string_view declaration);

/**
 * @brief Scans function definitions and declarations, including member, friend, and variable declarations.
 */
class FunctionCommand : public ScannerCommand {
public:
    std::expected<void, std::string>
    execute(ts::Node const& node, std::string_view source, Context& ctx, ScopeManager& scopeManager) const override;
};

}  // namespace vibe::detail
