#include "analysis/syntax.hpp"

#include "util/ranges.hpp"
#include "util/treesitter.hpp"
#include "util/treesitter_node.hpp"
#include "util/treesitter_views.hpp"

#include <tree_sitter/api.h>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

namespace vibe::analysis::syntax {

namespace ranges = vibe::util::ranges;

constexpr auto kBinaryExpression = "binary_expression";
constexpr auto kLeft = "left";
constexpr auto kRight = "right";
constexpr auto kArgument = "argument";
constexpr auto kUnaryExpression = "unary_expression";
constexpr auto kConditionClause = "condition_clause";
constexpr auto kValue = "value";

namespace {

constexpr auto kDeclaratorField = "declarator";
constexpr auto kDeclaratorSuffix = "declarator";
constexpr auto kFunctionDeclaratorType = "function_declarator";
constexpr auto kReferenceDeclaratorType = "reference_declarator";
constexpr auto kPointerDeclaratorType = "pointer_declarator";
constexpr auto kAttributedDeclaratorType = "attributed_declarator";
constexpr auto kLambdaExpressionType = "lambda_expression";

TSFieldId
fieldId(std::string_view name)
{
    thread_local std::map<std::string_view, TSFieldId> cache;
    if (auto const found = cache.find(name); found != cache.end())
        return found->second;

    auto const id =
        ts_language_field_id_for_name(tree_sitter_cpp(), name.data(), static_cast<std::uint32_t>(name.size()));
    cache.emplace(name, id);

    return id;
}

std::string_view
between(ts::Node const& left, ts::Node const& right, std::string_view source)
{
    auto const start = left.endByte();
    auto const end = right.startByte();
    if (start > end || end > source.size())
        return {};

    auto text = source.substr(start, end - start);
    auto const whitespace = [](char character) { return std::isspace(static_cast<unsigned char>(character)) != 0; };
    text.remove_prefix(std::ranges::find_if_not(text, whitespace) - text.begin());
    text.remove_suffix(std::ranges::find_if_not(text | std::views::reverse, whitespace) - text.rbegin());

    return text;
}

}  // namespace

std::optional<ts::Node>
field(ts::Node const& node, std::string_view field)
{
    auto const child = ts_node_child_by_field_id(node.raw(), fieldId(field));
    if (ts_node_is_null(child))
        return std::nullopt;

    return ts::Node(child);
}

ts::Node
unparen(ts::Node node)
{
    static constexpr auto kParenthesizedExpression = "parenthesized_expression";
    static constexpr auto kComment = "comment";

    while (node.type() == kParenthesizedExpression && node.namedChildCount() == 1) {
        auto const inner = node.namedChild(0);
        if (!inner || inner->type() == kComment)
            break;

        node = *inner;
    }

    return node;
}

std::string_view
text(ts::Node const& node, std::string_view source)
{
    auto const start = node.startByte();
    auto const end = node.endByte();
    if (start > end || end > source.size())
        return {};

    return source.substr(start, end - start);
}

std::string
operatorOf(ts::Node const& node, std::string_view source)
{
    static constexpr auto kOperator = "operator";
    static constexpr auto kAssignmentExpression = "assignment_expression";
    static constexpr auto kFieldExpression = "field_expression";
    static constexpr auto kField = "field";
    static constexpr auto kPointerExpression = "pointer_expression";
    static constexpr auto kTNR = " \t\n\r";

    if (auto const op = field(node, kOperator))
        return std::string(text(*op, source));

    auto const type = node.type();
    if (type == kBinaryExpression || type == kAssignmentExpression) {
        auto const left = field(node, kLeft);
        auto const right = field(node, kRight);
        if (left && right)
            return std::string(between(*left, *right, source));
    } else if (type == kFieldExpression) {
        auto const argument = field(node, kArgument);
        auto const member = field(node, kField);
        if (argument && member)
            return std::string(between(*argument, *member, source));
    } else if (type == kUnaryExpression || type == kPointerExpression) {
        auto const argument = field(node, kArgument);
        if (argument.has_value()) {
            auto const prefix = source.substr(node.startByte(), argument->startByte() - node.startByte());
            auto const end = prefix.find_last_not_of(kTNR);
            return std::string(end == std::string_view::npos ? prefix : prefix.substr(0, end + 1));
        }
    }

    return {};
}

std::string
key(ts::Node const& node, std::string_view source)
{
    static constexpr auto kBlockCommentClose = "*/";
    static constexpr auto kThis = "this->";
    static constexpr auto kDereferencedThisPrefix = "(*this).";

    auto const inner = unparen(node);
    auto const raw = text(inner, source);
    std::string result;
    result.reserve(raw.size());
    for (std::size_t index = 0; index < raw.size(); ++index) {
        auto const ch = raw[index];
        if (ch == '/' && index + 1 < raw.size() && raw[index + 1] == '/') {
            while (index < raw.size() && raw[index] != '\n')
                ++index;

            continue;
        }

        if (ch == '/' && index + 1 < raw.size() && raw[index + 1] == '*') {
            auto const end = raw.find(kBlockCommentClose, index + 2);
            index = end == std::string_view::npos ? raw.size() : end + 1;
            continue;
        }

        if (std::isspace(static_cast<unsigned char>(ch)) == 0)
            result += ch;
    }

    if (result.starts_with(kThis)) {
        result.erase(0, std::string_view(kThis).size());
    } else if (result.starts_with(kDereferencedThisPrefix)) {
        result.erase(0, std::string_view(kDereferencedThisPrefix).size());
    }

    return result;
}

std::vector<ts::Node>
conjuncts(ts::Node const& node, std::string_view source)
{
    static constexpr auto kRvalueReference = "&&";
    static constexpr auto kAnd = "and";

    std::vector<ts::Node> parts;
    auto const visit = [&](auto const& self, ts::Node current) -> void {
        current = unparen(current);
        if (current.type() == kConditionClause) {
            if (auto const value = field(current, kValue))
                self(self, *value);

            return;
        }

        if (current.type() == kBinaryExpression) {
            auto const op = operatorOf(current, source);
            if (op == kRvalueReference || op == kAnd) {
                if (auto const left = field(current, kLeft))
                    self(self, *left);

                if (auto const right = field(current, kRight))
                    self(self, *right);

                return;
            }
        }

        parts.push_back(current);
    };
    visit(visit, node);

    return parts;
}

std::optional<std::string>
impliesWhen(
    ts::Node node,
    bool value,
    std::string_view source,
    std::function<std::optional<std::string>(ts::Node const&, bool)> const& atom
)
{
    static constexpr auto kLogicalNotOperator = "!";
    static constexpr auto kNot = "not";

    node = unparen(node);
    if (node.type() == kConditionClause) {
        if (auto const inner = field(node, kValue))
            return impliesWhen(*inner, value, source, atom);
    }

    if (node.type() == kUnaryExpression) {
        auto const op = operatorOf(node, source);
        if (op == kLogicalNotOperator || op == kNot) {
            if (auto const arg = field(node, kArgument))
                return impliesWhen(*arg, !value, source, atom);
        }
    }

    if (node.type() == kBinaryExpression) {
        auto const op = operatorOf(node, source);
        bool const andOp = op == "&&" || op == "and";
        bool const orOp = op == "||" || op == "or";
        if (andOp || orOp) {
            auto const left = field(node, kLeft);
            auto const right = field(node, kRight);
            if (left && right) {
                auto first = impliesWhen(*left, value, source, atom);
                if ((andOp && value) || (orOp && !value)) {
                    if (first.has_value())
                        return first;

                    return impliesWhen(*right, value, source, atom);
                }

                auto const second = impliesWhen(*right, value, source, atom);
                return first && second ? first : std::nullopt;
            }
        }
    }

    return atom(node, value);
}

bool
isFunctionLike(ts::Node const& node)
{
    static constexpr auto kFunctionDefinition = "function_definition";
    static constexpr auto kLambdaExpression = "lambda_expression";

    auto const type = node.type();

    return type == kFunctionDefinition || type == kLambdaExpression;
}

std::optional<ts::Node>
functionBody(ts::Node const& node)
{
    static constexpr auto kBody = "body";

    return field(node, kBody);
}

bool
isEvaluatedByCall(ts::Node const& function, ts::Node const& node)
{
    static constexpr auto kFieldInitializerList = "field_initializer_list";

    auto const contains = [&](ts::Node const& outer) {
        return outer.startByte() <= node.startByte() && node.endByte() <= outer.endByte();
    };
    if (auto const body = functionBody(function); body && contains(*body))
        return true;

    return std::ranges::any_of(ts::views::namedChildren(function), [&](ts::Node const& child) {
        return child.type() == kFieldInitializerList && contains(child);
    });
}

std::optional<ts::Node>
enclosingFunction(ts::Node const& node)
{
    return ts::views::ancestors(node)
        | std::views::filter([&](ts::Node const& current) {
               return isFunctionLike(current)
                   && (current.type() != kLambdaExpressionType || isEvaluatedByCall(current, node));
           })
        | ranges::first;
}

bool
isDeclaredName(ts::Node const& identifier)
{
    // A declared name is the end of a chain of `declarator` fields: through pointer, reference, array, and
    // init declarators up to the declaration or parameter that owns them. Any other position, such as an
    // array bound or an initializer, holds a reference. Expression names stop at their first ancestor.
    auto child = identifier;
    for (auto current = identifier.parent(); current; child = *current, current = current->parent()) {
        auto const declarator = field(*current, kDeclaratorField);
        if (not declarator.has_value() || *declarator != child)
            return false;

        if (not current->type().ends_with(kDeclaratorSuffix))
            return true;
    }

    return false;
}

std::optional<ts::Node>
declaredIdentifier(ts::Node declarator)
{
    static constexpr auto kIdentifier = "identifier";
    static constexpr auto kFieldIdentifier = "field_identifier";
    static constexpr auto kStructuredBindingDeclarator = "structured_binding_declarator";

    constexpr int kMaximumDeclaratorDepth = 16;
    for (int depth = 0; depth < kMaximumDeclaratorDepth; ++depth) {
        auto const type = declarator.type();
        if (type == kIdentifier || type == kFieldIdentifier)
            return declarator;

        if (type == kStructuredBindingDeclarator)
            return std::nullopt;

        if (auto const inner = field(declarator, kDeclaratorSuffix)) {
            declarator = *inner;
            continue;
        }

        auto const next = ts::views::namedChildren(declarator)
            | std::views::filter(ts::ofType(kIdentifier, kReferenceDeclaratorType, kPointerDeclaratorType))
            | ranges::first;
        if (not next.has_value())
            return std::nullopt;

        declarator = *next;
    }

    return std::nullopt;
}

std::optional<ts::Node>
functionDeclarator(ts::Node const& function)
{
    auto declarator = field(function, kDeclaratorField);
    constexpr int kMaximumDeclaratorDepth = 16;
    for (int depth = 0; depth < kMaximumDeclaratorDepth && declarator.has_value(); ++depth) {
        auto const type = declarator->type();
        if (type == kFunctionDeclaratorType)
            return declarator;

        if (type != kReferenceDeclaratorType && type != kPointerDeclaratorType && type != kAttributedDeclaratorType)
            return std::nullopt;

        // `T& f()` nests the function declarator inside a reference declarator, which has no fields.
        auto inner = field(*declarator, kDeclaratorField);
        if (not inner.has_value()) {
            inner = ts::views::namedChildren(*declarator)
                | std::views::filter([](ts::Node const& child) { return child.type().ends_with(kDeclaratorSuffix); })
                | ranges::first;
        }

        declarator = inner;
    }

    return std::nullopt;
}

}  // namespace vibe::analysis::syntax
