#pragma once

#include "core/types.hpp"
#include "util/treesitter_node.hpp"

#include <optional>
#include <string>
#include <vector>

namespace vibe::detail {

/**
 * @brief What a function declarator says about a callable, before it is stored as a function or member function.
 */
struct Callable {
    std::string name;
    std::string owner;
    std::vector<TemplateParameter> ownerTemplateParams;
    bool ownsTemplateHeader{true};
    std::string returnType;
    std::vector<Parameter> parameters;
    std::vector<CallReference> calls;
    CallableQualifiers qualifiers;
    bool isConst{};
    bool isStatic{};
    bool isVirtual{};
    bool isOverride{};
    bool isPureVirtual{};
};

/**
 * @brief The declared name and the innermost declarator that binds it, as in `*(&f)(int)`.
 */
struct DeclaratorParts {
    ts::Node name;
    std::optional<ts::Node> binding;
};

}  // namespace vibe::detail
