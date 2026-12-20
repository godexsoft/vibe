#include "analysis/detail/branch_expression.hpp"

#include "analysis/branch_states.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <exception>
#include <ranges>
#include <string>
#include <string_view>

namespace vibe::analysis::detail {
namespace {

constexpr auto kTrueLiteral = "true";
constexpr auto kFalseLiteral = "false";
constexpr auto kOrOperator = "||";
constexpr auto kAndOperator = "&&";
constexpr auto kNotOperator = "!";
constexpr auto kOpenParen = "(";
constexpr auto kCloseParen = ")";
constexpr auto kDefinedOperator = "defined";

using State = BranchState;

bool
isIdentifierChar(char ch)
{
    return std::isalnum(static_cast<unsigned char>(ch)) != 0 || ch == '_';
}

State
numeric(std::string_view value)
{
    value = trim(value);
    if (value.empty())
        return State::Unknown;

    if (value == kTrueLiteral)
        return State::Active;

    if (value == kFalseLiteral)
        return State::Inactive;

    try {
        std::size_t consumed = 0;
        auto const number = std::stoll(std::string(value), &consumed, 0);
        if (consumed == value.size())
            return number == 0 ? State::Inactive : State::Active;
    } catch (std::exception const&) {
        return State::Unknown;
    }

    return State::Unknown;
}

}  // namespace

BranchState
negate(BranchState value)
{
    if (value == State::Active)
        return State::Inactive;

    if (value == State::Inactive)
        return State::Active;

    return State::Unknown;
}

BranchState
both(BranchState left, BranchState right)
{
    if (left == State::Inactive || right == State::Inactive)
        return State::Inactive;

    if (left == State::Active && right == State::Active)
        return State::Active;

    return State::Unknown;
}

BranchState
either(BranchState left, BranchState right)
{
    return negate(both(negate(left), negate(right)));
}

std::string_view
trim(std::string_view text)
{
    auto const whitespace = [](char character) { return std::isspace(static_cast<unsigned char>(character)) != 0; };
    text.remove_prefix(std::ranges::find_if_not(text, whitespace) - text.begin());
    text.remove_suffix(std::ranges::find_if_not(text | std::views::reverse, whitespace) - text.rbegin());

    return text;
}

std::string_view
takeIdentifier(std::string_view& input)
{
    input = trim(input);
    std::size_t i = 0;
    while (i < input.size() && isIdentifierChar(input[i]))
        ++i;

    auto const word = input.substr(0, i);
    input.remove_prefix(i);

    return word;
}

BranchExpression::BranchExpression(std::string_view input, MacroDefinitions const& defines)
    : input_(input)
    , defines_(defines)
{
}

BranchState
BranchExpression::evaluate()
{
    auto const result = disjunction();
    return trim(input_).empty() ? result : State::Unknown;
}

BranchState
BranchExpression::disjunction()
{
    auto result = conjunction();
    while (matchesAndConsumes(kOrOperator))
        result = either(result, conjunction());

    return result;
}

BranchState
BranchExpression::conjunction()
{
    auto result = unary();
    while (matchesAndConsumes(kAndOperator))
        result = both(result, unary());

    return result;
}

BranchState
BranchExpression::unary()
{
    if (matchesAndConsumes(kNotOperator))
        return negate(unary());

    if (matchesAndConsumes(kOpenParen)) {
        auto const result = disjunction();
        return matchesAndConsumes(kCloseParen) ? result : State::Unknown;
    }

    auto const word = takeIdentifier(input_);
    if (word.empty())
        return State::Unknown;

    if (word == kDefinedOperator) {
        bool const parenthesized = matchesAndConsumes(kOpenParen);
        auto const name = takeIdentifier(input_);
        if (name.empty() || (parenthesized && !matchesAndConsumes(kCloseParen)))
            return State::Unknown;

        auto const found = defines_.find(std::string(name));
        if (found == defines_.end())
            return State::Unknown;

        return found->second.has_value() ? State::Active : State::Inactive;
    }

    auto const literal = numeric(word);
    if (literal != State::Unknown)
        return literal;

    auto const found = defines_.find(std::string(word));
    if (found == defines_.end())
        return State::Unknown;

    if (not found->second.has_value())
        return State::Inactive;

    return numeric(*found->second);
}

bool
BranchExpression::matchesAndConsumes(std::string_view token)
{
    input_ = trim(input_);
    if (!input_.starts_with(token))
        return false;

    input_.remove_prefix(token.size());

    return true;
}

}  // namespace vibe::analysis::detail
