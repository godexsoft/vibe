#pragma once

#include "util/treesitter_node.hpp"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/**
 * @brief Small queries on C++ syntax nodes shared by type resolution, flow analysis, and the Lua API.
 */
namespace vibe::analysis::syntax {

/**
 * @brief The child in a field, looked up by the grammar's field id instead of its name on every call.
 *
 * @param node The parent
 * @param field The field name, a string literal
 * @return The child, or nothing
 */
std::optional<ts::Node>
field(ts::Node const& node, std::string_view field);

/**
 * @brief Strips parentheses around an expression: `((x))` gives `x`.
 *
 * @param node The expression
 * @return The innermost expression
 */
ts::Node
unparen(ts::Node node);

/**
 * @brief The source text of a node.
 *
 * @param node The node
 * @param source The source the node's tree was parsed from
 * @return The text
 */
std::string_view
text(ts::Node const& node, std::string_view source);

/**
 * @brief The operator of a binary, unary, update, assignment, or field expression, such as `&&` or `->`.
 *
 * @param node The expression
 * @param source The source text
 * @return The operator, or an empty string for other nodes
 */
std::string
operatorOf(ts::Node const& node, std::string_view source);

/**
 * @brief Normalized text of an expression: no whitespace or comments, and no leading `this->`.
 *
 * Two expressions with the same key name the same thing as far as a syntactic check can tell.
 *
 * @param node The expression
 * @param source The source text
 * @return The key
 */
std::string
key(ts::Node const& node, std::string_view source);

/**
 * @brief The operands of a chain of `&&`, `and`, or a condition clause, flattened left to right.
 *
 * @param node The condition
 * @param source The source text
 * @return The conjuncts; the node itself when it is not a conjunction
 */
std::vector<ts::Node>
conjuncts(ts::Node const& node, std::string_view source);

/**
 * @brief Finds a reason an atomic predicate must hold when a Boolean expression has a given value.
 *
 * @param node The Boolean expression
 * @param value The expression's assumed truth value
 * @param source The source text
 * @param atom Callback that identifies a reason for an atomic predicate
 * @return The reason, or nothing when the expression does not imply one
 */
std::optional<std::string>
impliesWhen(
    ts::Node node,
    bool value,
    std::string_view source,
    std::function<std::optional<std::string>(ts::Node const&, bool)> const& atom
);

/**
 * @brief Whether a node is a function definition or a lambda expression.
 *
 * @param node The node
 * @return Whether it has its own body and flow
 */
bool
isFunctionLike(ts::Node const& node);

/**
 * @brief The body of a function definition or lambda expression.
 *
 * @param node The function or lambda
 * @return The body, or nothing for declarations without one
 */
std::optional<ts::Node>
functionBody(ts::Node const& node);

/**
 * @brief Whether a node runs when the function or lambda is called, rather than where it is defined.
 *
 * Only the body runs inside, along with a constructor's member initializers. A lambda's captures and
 * a function's parameters and default arguments are evaluated by the code around them.
 *
 * @param function The function or lambda
 * @param node A node inside it
 * @return Whether the node runs as part of the call
 */
bool
isEvaluatedByCall(ts::Node const& function, ts::Node const& node);

/**
 * @brief The innermost function definition or lambda whose call evaluates a node.
 *
 * A node in a lambda's capture list belongs to the code that creates the lambda; see `isEvaluatedByCall`.
 *
 * @param node The node
 * @return The function or lambda, or nothing at namespace scope
 */
std::optional<ts::Node>
enclosingFunction(ts::Node const& node);

/**
 * @brief The identifier a declarator declares, looking through pointer, reference, and array declarators.
 *
 * @param declarator The declarator
 * @return The identifier, or nothing for structured bindings and abstract declarators
 */
std::optional<ts::Node>
declaredIdentifier(ts::Node declarator);

/**
 * @brief Whether an identifier is the name a declarator introduces, rather than a reference to something.
 *
 * True for `x` in `int x = 1;`, `T* x`, or a parameter `T x`; false for names in initializers and array bounds.
 *
 * @param identifier The identifier
 * @return Whether it is a declared name
 */
bool
isDeclaredName(ts::Node const& identifier);

/**
 * @brief The function declarator of a function definition or declaration, looking through the pointer and
 * reference declarators of its return type.
 *
 * @param function A function definition, declaration, or field declaration
 * @return The function declarator, or nothing when the declarator is not a function's
 */
std::optional<ts::Node>
functionDeclarator(ts::Node const& function);

}  // namespace vibe::analysis::syntax
