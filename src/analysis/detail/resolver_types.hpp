#pragma once

#include "util/treesitter_node.hpp"

#include <optional>
#include <string>

namespace vibe::analysis::detail {

/**
 * @brief How a call expression names its target: by plain or qualified name, or as a member of a receiver.
 */
struct Callee {
    /**
     * @brief The callee spelling; anything other than a name or member access is `Other`.
     */
    enum class Form { Plain, Qualified, Member, Other };

    Form form{Form::Other};
    std::string name;
    std::string qualifier;
    std::optional<ts::Node> receiver;
    std::string op;
    std::optional<ts::Node> templateArgs;
};

}  // namespace vibe::analysis::detail
