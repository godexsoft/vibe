#pragma once

#include "parse/detail/scanner_command.hpp"

#include <string>
#include <string_view>

namespace vibe::detail {

bool
isMemberGroupStart(std::string_view comment);

/**
 * @brief Records a comment, and the declaration it documents, for declarations to claim when they are scanned.
 */
class CommentCommand : public ScannerCommand {
public:
    std::expected<void, std::string>
    execute(ts::Node const& node, std::string_view source, Context& ctx, ScopeManager&) const override;

private:
    static bool
    isDocComment(std::string_view commentText);
};

}  // namespace vibe::detail
