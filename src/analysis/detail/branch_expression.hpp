#pragma once

#include "analysis/branch_states.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace vibe::analysis::detail {

using MacroDefinitions = std::unordered_map<std::string, std::optional<std::string>>;

/**
 * @brief An open `#if` group: the state outside it, whether a branch so far may be taken, and whether `#else` was seen.
 */
struct BranchFrame {
    BranchState parent{};
    BranchState taken{};
    bool elseSeen = false;
};

BranchState
negate(BranchState value);

BranchState
both(BranchState left, BranchState right);

BranchState
either(BranchState left, BranchState right);

std::string_view
trim(std::string_view text);

std::string_view
takeIdentifier(std::string_view& input);

/**
 * @brief Evaluates the supported preprocessor expression subset, preserving uncertainty.
 */
class BranchExpression {
public:
    BranchExpression(std::string_view input, MacroDefinitions const& defines);

    BranchState
    evaluate();

private:
    BranchState
    disjunction();

    BranchState
    conjunction();

    BranchState
    unary();

    bool
    matchesAndConsumes(std::string_view token);

    std::string_view input_;
    MacroDefinitions const& defines_;
};

}  // namespace vibe::analysis::detail
