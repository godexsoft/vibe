#include "analysis/flow.hpp"

#include "analysis/node_key.hpp"
#include "analysis/syntax.hpp"
#include "util/ranges.hpp"
#include "util/treesitter_node.hpp"
#include "util/treesitter_views.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <deque>
#include <functional>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vibe::analysis {

namespace ranges = vibe::util::ranges;

constexpr auto kComment = "comment";
constexpr auto kValue = "value";
constexpr auto kWhileStatement = "while_statement";
constexpr auto kDoStatement = "do_statement";
constexpr auto kForStatement = "for_statement";
constexpr auto kForRangeLoop = "for_range_loop";
constexpr auto kCompoundStatement = "compound_statement";
constexpr auto kIfStatement = "if_statement";
constexpr auto kCondition = "condition";
constexpr auto kConsequence = "consequence";
constexpr auto kAlternative = "alternative";
constexpr auto kElseClause = "else_clause";
constexpr auto kBody = "body";
constexpr auto kRight = "right";
constexpr auto kCaseStatement = "case_statement";
constexpr auto kLeft = "left";
constexpr auto kArgumentList = "argument_list";
constexpr auto kBinaryExpression = "binary_expression";
constexpr auto kConditionalExpression = "conditional_expression";
constexpr auto kCommaExpression = "comma_expression";
constexpr auto kAssignmentExpression = "assignment_expression";
constexpr auto kLogicalAnd = "&&";
constexpr auto kLogicalOr = "||";
constexpr auto kCommaOperator = ",";

namespace {

constexpr std::size_t kEntry = 0;
constexpr std::size_t kExit = 1;

NodeKey
nodeId(ts::Node const& node)
{
    return NodeKey(node);
}

std::vector<ts::Node>
statementsOf(ts::Node const& node, std::vector<std::string_view> const& skipFields)
{
    auto const skipped = skipFields
        | ranges::filterMap([&](std::string_view name) { return syntax::field(node, name); })
        | std::ranges::to<std::vector>();
    auto const isStatement = [&](ts::Node const& child) {
        return child.type() != kComment && !std::ranges::contains(skipped, child);
    };

    return ts::views::namedChildren(node) | std::views::filter(isStatement) | std::ranges::to<std::vector>();
}

/**
 * @brief The expression a condition clause tests: its value, which may be a declaration.
 */
ts::Node
conditionValue(ts::Node const& condition)
{
    static constexpr auto kConditionClause = "condition_clause";

    if (condition.type() == kConditionClause) {
        if (auto const value = syntax::field(condition, kValue))
            return *value;
    }

    return condition;
}

bool
isLoop(std::string_view type)
{
    return type == kWhileStatement || type == kDoStatement || type == kForStatement || type == kForRangeLoop;
}

bool
contains(ts::Node const& enclosing, ts::Node const& enclosed)
{
    return enclosing.startByte() <= enclosed.startByte() && enclosed.endByte() <= enclosing.endByte();
}

bool
isOtherInSameArgumentAsTarget(ts::Node const& candidate, ts::Node const& other, ts::Node const& target)
{
    auto ancestor = other.parent();
    while (ancestor && contains(*ancestor, target)) {
        if (ancestor->type() == kArgumentList && contains(*ancestor, candidate)) {
            for (auto const& argument : ts::views::namedChildren(*ancestor)) {
                if (contains(argument, other) && contains(argument, target))
                    return !contains(argument, candidate);
            }
        }

        ancestor = ancestor->parent();
    }

    return false;
}

bool
isEventGuardImplied(
    ts::Node const& event,
    ts::Node const& candidate,
    std::optional<ts::Node> target,
    std::string_view source
)
{
    auto child = event;
    auto parent = child.parent();
    while (parent) {
        bool optional = false;
        if (parent->type() == kConditionalExpression) {
            optional = std::ranges::any_of(std::array{kConsequence, kAlternative}, [&](auto const field) {
                auto const branch = parent->childByFieldName(field);
                return branch && contains(*branch, child);
            });
        } else if (parent->type() == kBinaryExpression) {
            auto const op = syntax::operatorOf(*parent, source);
            if (op == kLogicalAnd || op == kLogicalOr) {
                if (auto right = parent->childByFieldName(kRight); right && contains(*right, child))
                    optional = true;
            }
        }

        if (optional && !contains(child, candidate) && (!target || !contains(child, *target)))
            return false;

        child = *parent;
        parent = child.parent();
    }

    return true;
}

}  // namespace

std::string_view
Flow::order(ts::Node const& first, ts::Node const& second) const
{
    static constexpr auto kBefore = "before";
    static constexpr auto kAfter = "after";
    static constexpr auto kExclusive = "exclusive";
    static constexpr auto kUnordered = "unordered";
    static constexpr auto kUnknown = "unknown";
    if (first == second)
        return kUnknown;

    if (contains(first, second))
        return kAfter;

    if (contains(second, first))
        return kBefore;

    auto ancestor = first.parent();
    while (ancestor && !contains(*ancestor, second))
        ancestor = ancestor->parent();

    if (not ancestor.has_value())
        return kUnknown;

    auto const branch = [&](ts::Node const& node) -> std::string_view {
        for (auto const field : {kCondition, kConsequence, kAlternative, kLeft, kRight}) {
            if (auto child = ancestor->childByFieldName(field); child && contains(*child, node))
                return field;
        }

        return {};
    };
    auto const left = branch(first);
    auto const right = branch(second);
    if (ancestor->type() == kConditionalExpression) {
        if ((left == kConsequence && right == kAlternative) || (left == kAlternative && right == kConsequence))
            return kExclusive;

        if (left == kCondition || right == kCondition)
            return left == kCondition ? kBefore : kAfter;
    }

    if (ancestor->type() == kArgumentList)
        return kUnordered;

    if (ancestor->type() == kCommaExpression)
        return first.startByte() < second.startByte() ? kBefore : kAfter;

    if (ancestor->type() == kBinaryExpression) {
        auto const op = syntax::operatorOf(*ancestor, source_);
        if (op == kCommaOperator || op == kLogicalAnd || op == kLogicalOr)
            return first.startByte() < second.startByte() ? kBefore : kAfter;

        return kUnordered;
    }

    if (ancestor->type() == kAssignmentExpression) {
        if (left == kRight && right == kLeft)
            return kBefore;

        if (left == kLeft && right == kRight)
            return kAfter;
    }

    return kUnknown;
}

std::vector<std::size_t>
Flow::latestBefore(ts::Node const& target, std::vector<ts::Node> const& events) const
{
    constexpr auto kBefore = "before";
    constexpr auto kUnordered = "unordered";
    auto const indices = std::views::iota(0uz, events.size());
    auto const mayReach = [&](std::size_t index) {
        auto const relation = order(events[index], target);
        return relation == kBefore || relation == kUnordered;
    };
    auto const supersedes = [&](std::size_t other, std::size_t index) {
        return other != index
            && order(events[other], target) == kBefore
            && isEventGuardImplied(events[other], events[index], target, source_)
            && (order(events[index], events[other]) == kBefore
                || isOtherInSameArgumentAsTarget(events[index], events[other], target));
    };
    auto const isLatest = [&](std::size_t index) {
        return std::ranges::none_of(indices, [&](std::size_t other) { return supersedes(other, index); });
    };

    return indices | std::views::filter(mayReach) | std::views::filter(isLatest) | std::ranges::to<std::vector>();
}

std::vector<std::size_t>
Flow::latest(std::vector<ts::Node> const& events) const
{
    constexpr auto kBefore = "before";
    auto const indices = std::views::iota(0uz, events.size());
    auto const supersedes = [&](std::size_t other, std::size_t index) {
        return other != index
            && order(events[index], events[other]) == kBefore
            && isEventGuardImplied(events[other], events[index], std::nullopt, source_);
    };
    auto const isLatest = [&](std::size_t index) {
        return std::ranges::none_of(indices, [&](std::size_t other) { return supersedes(other, index); });
    };

    return indices | std::views::filter(isLatest) | std::ranges::to<std::vector>();
}

Flow::Flow(ts::Node function, std::string_view source, std::function<bool(ts::Node const&)> isExitCall)
    : function_(function)
    , source_(source)
    , isExitCall_(std::move(isExitCall))
{
    static constexpr auto kTranslationUnit = "translation_unit";
    static constexpr auto kFieldInitializerList = "field_initializer_list";

    add(Kind::Entry, function_, false);
    add(Kind::Exit, function_, false);
    if (function_.type() != kTranslationUnit) {
        // A constructor's member initializers run in order before its body.
        Frontier in{{.from = kEntry}};
        for (auto const& child : ts::views::namedChildren(function_)) {
            if (child.type() != kFieldInitializerList)
                continue;

            for (auto const& initializer : ts::views::namedChildren(child)) {
                auto const element = add(Kind::Statement, initializer, true);
                connect(in, element);
                in = {{.from = element}};
            }
        }

        if (auto const body = syntax::functionBody(function_)) {
            auto const out = build(*body, std::move(in));
            connect(out, kExit);
        }
    }

    finish();
}

ts::Node
Flow::function() const
{
    return function_;
}

std::vector<Flow::Element> const&
Flow::elements() const
{
    return elements_;
}

std::size_t
Flow::add(Kind kind, ts::Node node, bool registerNode)
{
    elements_.push_back({.kind = kind, .node = node});
    incoming_.emplace_back();
    outgoing_.emplace_back();
    auto const index = elements_.size() - 1;
    if (registerNode)
        byNode_.emplace(nodeId(node), index);

    return index;
}

void
Flow::connect(Frontier const& from, std::size_t to)
{
    for (auto const& dangling : from) {
        edges_
            .push_back({.from = dangling.from, .to = to, .value = dangling.value, .exceptional = dangling.exceptional});
        outgoing_[dangling.from].push_back(edges_.size() - 1);
        incoming_[to].push_back(edges_.size() - 1);
    }
}

bool
Flow::isExitStatement(ts::Node const& statement) const
{
    static constexpr auto kExpressionStatement = "expression_statement";
    static constexpr auto kThrowExpression = "throw_expression";
    static constexpr auto kCallExpression = "call_expression";

    auto const child = statement.namedChild(0);
    if (statement.type() != kExpressionStatement || not child.has_value())
        return false;

    auto const expression = syntax::unparen(*child);
    if (expression.type() == kThrowExpression)
        return true;

    return expression.type() == kCallExpression && isExitCall_ && isExitCall_(expression);
}

Flow::Frontier
Flow::buildSequence(std::vector<ts::Node> const& statements, Frontier in)
{
    for (auto const& statement : statements)
        in = build(statement, std::move(in));

    return in;
}

Flow::Frontier
Flow::build(ts::Node statement, Frontier in)
{
    static constexpr auto kReturnStatement = "return_statement";
    static constexpr auto kCoReturnStatement = "co_return_statement";
    static constexpr auto kThrowStatement = "throw_statement";
    static constexpr auto kGotoStatement = "goto_statement";
    static constexpr auto kBreakStatement = "break_statement";
    static constexpr auto kContinueStatement = "continue_statement";
    static constexpr auto kLabeledStatement = "labeled_statement";
    static constexpr auto kAttributedStatement = "attributed_statement";
    static constexpr auto kLabel = "label";
    static constexpr auto kInitializer = "initializer";
    static constexpr auto kUpdate = "update";
    static constexpr auto kSwitchStatement = "switch_statement";
    static constexpr auto kTryStatement = "try_statement";
    static constexpr auto kCatchClause = "catch_clause";
    static constexpr auto kPreprocIf = "preproc_if";
    static constexpr auto kPreprocIfdef = "preproc_ifdef";
    static constexpr auto kPreprocElif = "preproc_elif";
    static constexpr auto kPreprocElifdef = "preproc_elifdef";
    static constexpr auto kPreprocElse = "preproc_else";
    static constexpr auto kName = "name";

    auto const type = statement.type();
    auto const simple = [&] {
        auto const element = add(Kind::Statement, statement, true);
        connect(in, element);
        return element;
    };
    auto const join = [](Frontier left, Frontier const& right) {
        left.append_range(right);
        return left;
    };

    if (type == kComment)
        return in;

    if (type == kCompoundStatement)
        return buildSequence(statementsOf(statement, {}), std::move(in));

    if (type == kReturnStatement || type == kCoReturnStatement || type == kThrowStatement || type == kGotoStatement) {
        connect({{.from = simple()}}, kExit);
        return {};
    }

    if (type == kBreakStatement) {
        auto const element = simple();
        if (!loops_.empty())
            loops_.back().breaks.push_back({.from = element});

        return {};
    }

    if (type == kContinueStatement) {
        auto const element = simple();
        for (auto& loop : loops_ | std::views::reverse) {
            if (loop.acceptsContinue) {
                loop.continues.push_back({.from = element});
                break;
            }
        }

        return {};
    }

    if (type == kLabeledStatement || type == kAttributedStatement) {
        auto const statements = statementsOf(statement, {kLabel});
        return statements.empty() ? in : build(statements.back(), std::move(in));
    }

    if (type == kIfStatement) {
        auto const clause = syntax::field(statement, kCondition);
        if (not clause.has_value())
            return in;

        if (auto const initializer = syntax::field(*clause, kInitializer)) {
            for (auto const& part : statementsOf(*initializer, {}))
                in = build(part, std::move(in));
        }

        auto const condition = add(Kind::Condition, conditionValue(*clause), true);
        connect(in, condition);
        auto out = Frontier{};
        if (auto const consequence = syntax::field(statement, kConsequence)) {
            out = build(*consequence, {{.from = condition, .value = true}});
        } else {
            out = {{.from = condition, .value = true}};
        }

        auto alternative = syntax::field(statement, kAlternative);
        if (alternative && alternative->type() == kElseClause) {
            auto const statements = statementsOf(*alternative, {});
            alternative = statements.empty() ? std::nullopt : std::optional(statements.front());
        }

        auto const otherwise = alternative
            ? build(*alternative, {{.from = condition, .value = false}})
            : Frontier{{.from = condition, .value = false}};
        return join(std::move(out), otherwise);
    }

    if (type == kWhileStatement) {
        auto const clause = syntax::field(statement, kCondition);
        auto const condition = add(Kind::Condition, clause ? conditionValue(*clause) : statement, clause.has_value());
        connect(in, condition);
        loops_.push_back({.acceptsContinue = true});
        auto body = Frontier{{.from = condition, .value = true}};
        if (auto const node = syntax::field(statement, kBody))
            body = build(*node, std::move(body));

        auto const loop = std::move(loops_.back());
        loops_.pop_back();
        connect(join(std::move(body), loop.continues), condition);
        return join({{.from = condition, .value = false}}, loop.breaks);
    }

    if (type == kDoStatement) {
        auto const head = add(Kind::Join, statement, false);
        connect(in, head);
        loops_.push_back({.acceptsContinue = true});
        auto body = Frontier{{.from = head}};
        if (auto const node = syntax::field(statement, kBody))
            body = build(*node, std::move(body));

        auto const loop = std::move(loops_.back());
        loops_.pop_back();
        auto const conditionNode = syntax::field(statement, kCondition);
        auto const condition =
            add(Kind::Condition, conditionNode ? *conditionNode : statement, conditionNode.has_value());
        connect(join(std::move(body), loop.continues), condition);
        connect({{.from = condition, .value = true}}, head);
        return join({{.from = condition, .value = false}}, loop.breaks);
    }

    if (type == kForStatement) {
        if (auto const initializer = syntax::field(statement, kInitializer)) {
            auto const element = add(Kind::Statement, *initializer, true);
            connect(in, element);
            in = {{.from = element}};
        }

        auto const conditionNode = syntax::field(statement, kCondition);
        auto const head =
            conditionNode ? add(Kind::Condition, *conditionNode, true) : add(Kind::Join, statement, false);
        connect(in, head);
        loops_.push_back({.acceptsContinue = true});
        auto body = conditionNode ? Frontier{{.from = head, .value = true}} : Frontier{{.from = head}};
        if (auto const node = syntax::field(statement, kBody))
            body = build(*node, std::move(body));

        auto const loop = std::move(loops_.back());
        loops_.pop_back();
        auto back = join(std::move(body), loop.continues);
        if (auto const update = syntax::field(statement, kUpdate)) {
            auto const element = add(Kind::Statement, *update, true);
            connect(back, element);
            back = {{.from = element}};
        }

        connect(back, head);
        auto out = conditionNode ? Frontier{{.from = head, .value = false}} : Frontier{};
        return join(std::move(out), loop.breaks);
    }

    if (type == kForRangeLoop) {
        if (auto const initializer = syntax::field(statement, kInitializer)) {
            auto const element = add(Kind::Statement, *initializer, true);
            connect(in, element);
            in = {{.from = element}};
        }

        if (auto const range = syntax::field(statement, kRight)) {
            auto const element = add(Kind::Statement, *range, true);
            connect(in, element);
            in = {{.from = element}};
        }

        auto const next = add(Kind::Condition, statement, false);
        connect(in, next);
        loops_.push_back({.acceptsContinue = true});
        auto body = Frontier{{.from = next}};
        if (auto const node = syntax::field(statement, kBody))
            body = build(*node, std::move(body));

        auto const loop = std::move(loops_.back());
        loops_.pop_back();
        connect(join(std::move(body), loop.continues), next);
        return join({{.from = next}}, loop.breaks);
    }

    if (type == kSwitchStatement) {
        auto const clause = syntax::field(statement, kCondition);
        if (clause.has_value()) {
            if (auto const initializer = syntax::field(*clause, kInitializer)) {
                for (auto const& part : statementsOf(*initializer, {}))
                    in = build(part, std::move(in));
            }
        }

        auto const condition = add(Kind::Condition, clause ? conditionValue(*clause) : statement, clause.has_value());
        connect(in, condition);
        loops_.push_back({.acceptsContinue = false});
        Frontier fall;
        bool hasDefault = false;
        if (auto const body = syntax::field(statement, kBody)) {
            for (auto const& child : statementsOf(*body, {})) {
                if (child.type() == kCaseStatement) {
                    hasDefault = hasDefault || !syntax::field(child, kValue).has_value();
                    fall.push_back({.from = condition});
                    fall = buildSequence(statementsOf(child, {kValue}), std::move(fall));
                } else {
                    fall = build(child, std::move(fall));
                }
            }
        }

        auto const loop = std::move(loops_.back());
        loops_.pop_back();
        auto out = join(std::move(fall), loop.breaks);
        if (!hasDefault)
            out.push_back({.from = condition});

        return out;
    }

    if (type == kTryStatement) {
        auto const head = add(Kind::Join, statement, false);
        connect(in, head);
        auto const first = elements_.size();
        auto out = Frontier{};
        if (auto const body = syntax::field(statement, kBody))
            out = build(*body, {{.from = head}});

        auto const last = elements_.size();
        for (auto const& handler : statementsOf(statement, {kBody})) {
            if (handler.type() != kCatchClause)
                continue;
            // A handler may start after any statement of the try block.

            Frontier entry{{.from = head, .exceptional = true}};
            entry.append_range(std::views::iota(first, last) | std::views::transform([](std::size_t index) {
                                   return Dangling{.from = index, .exceptional = true};
                               }));

            if (auto const body = syntax::field(handler, kBody))
                out = join(std::move(out), build(*body, std::move(entry)));
        }

        return out;
    }

    if (type == kPreprocIf
        || type == kPreprocIfdef
        || type == kPreprocElif
        || type == kPreprocElifdef
        || type == kPreprocElse) {
        auto const statements = statementsOf(statement, {kName, kCondition, kAlternative});
        auto then = buildSequence(statements, in);
        if (type == kPreprocElse)
            return then;

        auto const alternative = syntax::field(statement, kAlternative);
        return join(std::move(then), alternative ? build(*alternative, in) : in);
    }

    auto const element = simple();
    if (isExitStatement(statement)) {
        connect({{.from = element}}, kExit);
        return {};
    }

    return {{.from = element}};
}

void
Flow::finish()
{
    reachable_.assign(elements_.size(), false);
    std::vector<std::size_t> stack{kEntry};
    reachable_[kEntry] = true;
    while (!stack.empty()) {
        auto const element = stack.back();
        stack.pop_back();
        for (auto const edge : outgoing_[element]) {
            auto const to = edges_[edge].to;
            if (!reachable_[to]) {
                reachable_[to] = true;
                stack.push_back(to);
            }
        }
    }
}

std::optional<std::size_t>
Flow::elementOf(ts::Node const& node) const
{
    if (auto const found = byNode_.find(nodeId(node)); found != byNode_.end())
        return found->second;

    if (node == function_)
        return std::nullopt;

    for (auto const& ancestor : ts::views::ancestors(node)) {
        if (auto const found = byNode_.find(nodeId(ancestor)); found != byNode_.end())
            return found->second;

        // A lambda asked about itself sits in this flow, and so do its captures; a lambda met on the way up
        // owns the node only when the node runs inside it.
        if (ancestor == function_ || (syntax::isFunctionLike(ancestor) && syntax::isEvaluatedByCall(ancestor, node)))
            return std::nullopt;
    }

    return std::nullopt;
}

Flow::Holds
Flow::holds(ts::Node const& node, Classifier const& classify) const
{
    auto const target = elementOf(node);
    if (not target.has_value())
        return {.status = Holds::Status::Entry};

    if (!reachable_[*target])
        return {.status = Holds::Status::Unreachable};

    Holds result{.status = Holds::Status::Guarded};
    std::vector<bool> visited(elements_.size(), false);
    std::deque<std::size_t> queue(incoming_[*target].begin(), incoming_[*target].end());
    bool reachedEntry = false;
    while (!queue.empty()) {
        auto const& edge = edges_[queue.front()];
        queue.pop_front();
        auto const from = edge.from;
        if (!reachable_[from])
            continue;

        auto const& element = elements_[from];
        if (edge.value.has_value()) {
            auto const verdict = classify(element.node, element.kind, edge.value);
            if (verdict.verdict == Verdict::Kill)
                return {.status = Holds::Status::Unguarded};

            if (verdict.verdict == Verdict::Gen) {
                result.gens.push_back({.node = element.node, .reason = verdict.reason, .value = edge.value});
                continue;
            }
        }

        if (from == kEntry) {
            reachedEntry = true;
            continue;
        }

        if (visited[from])
            continue;

        visited[from] = true;
        if (element.kind == Kind::Statement || element.kind == Kind::Condition) {
            auto const verdict = classify(element.node, element.kind, std::nullopt);
            if (verdict.verdict == Verdict::Kill)
                return {.status = Holds::Status::Unguarded};

            if (verdict.verdict == Verdict::Gen) {
                result.gens.push_back({.node = element.node, .reason = verdict.reason});
                continue;
            }
        }

        queue.append_range(incoming_[from]);
    }

    if (reachedEntry)
        return {.status = Holds::Status::Entry};

    return result;
}

Flow::Reaching
Flow::reaching(ts::Node const& node, Classifier const& classify, Paths paths) const
{
    auto const target = elementOf(node);
    if (not target.has_value())
        return {.entry = true};

    if (!reachable_[*target])
        return {.unreachable = true};

    Reaching result;
    std::vector<bool> visitedElements(elements_.size(), false);
    std::vector<bool> visitedEdges(edges_.size(), false);
    std::deque<std::size_t> queue(incoming_[*target].begin(), incoming_[*target].end());
    auto const decides = [&](ts::Node const& at, Kind kind, std::optional<bool> value) {
        auto const verdict = classify(at, kind, value);
        if (verdict.verdict == Verdict::Gen)
            result.gens.push_back({.node = at, .reason = verdict.reason, .value = value});

        return verdict.verdict != Verdict::None;
    };

    while (!queue.empty()) {
        auto const index = queue.front();
        queue.pop_front();
        if (visitedEdges[index])
            continue;

        visitedEdges[index] = true;
        auto const& edge = edges_[index];
        auto const from = edge.from;
        if (!reachable_[from] || (edge.exceptional && !paths.exceptions))
            continue;

        auto const& element = elements_[from];
        if (edge.value.has_value() && decides(element.node, element.kind, edge.value))
            continue;

        if (from == kEntry) {
            result.entry = true;
            continue;
        }

        if (visitedElements[from])
            continue;

        visitedElements[from] = true;
        auto const decisive = element.kind == Kind::Statement || element.kind == Kind::Condition;
        if (decisive && decides(element.node, element.kind, std::nullopt))
            continue;

        queue.append_range(incoming_[from]);
    }

    return result;
}

std::vector<Flow::Condition>
Flow::conditionsAt(ts::Node const& node) const
{
    static constexpr auto kBinaryExpression = "binary_expression";
    static constexpr auto kLeft = "left";
    static constexpr auto kLogicalAndOperator = "&&";
    static constexpr auto kAnd = "and";
    static constexpr auto kLogicalOrOperator = "||";
    static constexpr auto kOr = "or";
    static constexpr auto kConditionalExpression = "conditional_expression";
    static constexpr auto kConditionalOperator = "?:";
    static constexpr auto kIf = "if";
    static constexpr auto kElse = "else";
    static constexpr auto kWhile = "while";
    static constexpr auto kFor = "for";
    static constexpr auto kUnderscoreExit = "exit";

    std::vector<Condition> conditions;
    auto current = node;
    for (auto const& parent : ts::views::ancestors(node)) {
        if (parent == function_ || (syntax::isFunctionLike(parent) && syntax::isEvaluatedByCall(parent, node)))
            break;

        auto const type = parent.type();
        auto const is = [&](std::string_view field) {
            auto const child = syntax::field(parent, field);
            return child && *child == current;
        };
        if (type == kBinaryExpression && is(kRight)) {
            auto const op = syntax::operatorOf(parent, source_);
            auto const left = syntax::field(parent, kLeft);
            if (left && (op == kLogicalAndOperator || op == kAnd)) {
                conditions.push_back({.node = *left, .value = true, .kind = kLogicalAndOperator});
            } else if (left && (op == kLogicalOrOperator || op == kOr)) {
                conditions.push_back({.node = *left, .value = false, .kind = kLogicalOrOperator});
            }
        } else if (type == kConditionalExpression) {
            auto const condition = syntax::field(parent, kCondition);
            if (condition && is(kConsequence)) {
                conditions.push_back({.node = *condition, .value = true, .kind = kConditionalOperator});
            } else if (condition && is(kAlternative)) {
                conditions.push_back({.node = *condition, .value = false, .kind = kConditionalOperator});
            }
        } else if (type == kIfStatement) {
            auto const condition = syntax::field(parent, kCondition);
            if (condition && is(kConsequence)) {
                conditions.push_back({.node = conditionValue(*condition), .value = true, .kind = kIf});
            } else if (condition && is(kAlternative)) {
                conditions.push_back({.node = conditionValue(*condition), .value = false, .kind = kElse});
            }
        } else if (type == kElseClause) {
            if (auto const owner = parent.parent(); owner && owner->type() == kIfStatement) {
                if (auto const condition = syntax::field(*owner, kCondition))
                    conditions.push_back({.node = conditionValue(*condition), .value = false, .kind = kElse});
            }
        } else if ((type == kWhileStatement || type == kForStatement) && is(kBody)) {
            if (auto const condition = syntax::field(parent, kCondition)) {
                conditions.push_back({
                    .node = conditionValue(*condition),
                    .value = true,
                    .kind = type == kWhileStatement ? kWhile : kFor,
                });
            }
        } else if (type == kCompoundStatement || type == kCaseStatement) {
            auto const earlier = ts::views::namedChildren(parent)
                | std::views::take_while([&](ts::Node const& sibling) { return sibling != current; })
                | std::ranges::to<std::vector>();

            for (auto const& sibling : earlier | std::views::reverse) {
                if (sibling.type() != kIfStatement || syntax::field(sibling, kAlternative))
                    continue;

                auto const condition = syntax::field(sibling, kCondition);
                auto const consequence = syntax::field(sibling, kConsequence);
                if (condition && consequence && !canFallThrough(*consequence))
                    conditions.push_back({.node = conditionValue(*condition), .value = false, .kind = kUnderscoreExit});
            }
        }

        current = parent;
    }

    return conditions;
}

std::vector<ts::Node>
Flow::before(ts::Node const& node) const
{
    auto const target = elementOf(node);
    if (!target || !reachable_[*target])
        return {};

    if (idom_.empty()) {
        // Cooper, Harvey, and Kennedy's iterative dominator algorithm over reverse postorder.
        std::vector<std::size_t> order;
        std::vector<bool> seen(elements_.size(), false);
        auto const visit = [&](auto const& self, std::size_t element) -> void {
            seen[element] = true;
            for (auto const edge : outgoing_[element]) {
                if (!seen[edges_[edge].to])
                    self(self, edges_[edge].to);
            }

            order.push_back(element);
        };
        visit(visit, kEntry);
        std::ranges::reverse(order);
        std::vector<std::size_t> position(elements_.size(), 0);
        for (auto const [index, element] : std::views::enumerate(order))
            position[element] = index;

        constexpr auto kNone = static_cast<std::size_t>(-1);
        idom_.assign(elements_.size(), kNone);
        idom_[kEntry] = kEntry;
        auto const intersect = [&](std::size_t left, std::size_t right) {
            while (left != right) {
                while (position[left] > position[right])
                    left = idom_[left];

                while (position[right] > position[left])
                    right = idom_[right];
            }

            return left;
        };
        for (bool changed = true; changed;) {
            changed = false;
            for (auto const element : order) {
                if (element == kEntry)
                    continue;

                auto chosen = kNone;
                for (auto const edge : incoming_[element]) {
                    auto const from = edges_[edge].from;
                    if (!seen[from] || idom_[from] == kNone)
                        continue;

                    chosen = chosen == kNone ? from : intersect(from, chosen);
                }

                if (chosen != kNone && idom_[element] != chosen) {
                    idom_[element] = chosen;
                    changed = true;
                }
            }
        }
    }

    std::vector<ts::Node> result;
    for (auto element = idom_[*target]; element != kEntry && element < elements_.size(); element = idom_[element]) {
        auto const kind = elements_[element].kind;
        if (kind == Kind::Statement || kind == Kind::Condition)
            result.push_back(elements_[element].node);
    }

    return result;
}

std::vector<ts::Node>
Flow::between(ts::Node const& from, ts::Node const& to) const
{
    auto const start = elementOf(from);
    auto const end = elementOf(to);
    if (!start || !end)
        return {};

    auto const walk = [&](std::size_t origin, bool forward) {
        auto const neighbours = [&](std::size_t element) {
            return (forward ? outgoing_[element] : incoming_[element]) | std::views::transform([&](std::size_t edge) {
                       return forward ? edges_[edge].to : edges_[edge].from;
                   });
        };
        std::vector<bool> seen(elements_.size(), false);
        auto stack = neighbours(origin) | std::ranges::to<std::vector>();
        while (!stack.empty()) {
            auto const element = stack.back();
            stack.pop_back();
            if (seen[element])
                continue;

            seen[element] = true;
            stack.append_range(neighbours(element));
        }

        return seen;
    };
    auto const after = walk(*start, true);
    auto const reaching = walk(*end, false);
    auto const isBetween = [&](std::size_t element) {
        auto const kind = elements_[element].kind;
        return element != *start
            && element != *end
            && after[element]
            && reaching[element]
            && (kind == Kind::Statement || kind == Kind::Condition);
    };

    return std::views::iota(0uz, elements_.size())
        | std::views::filter(isBetween)
        | std::views::transform([&](std::size_t element) { return elements_[element].node; })
        | std::ranges::to<std::vector>();
}

bool
Flow::canFallThrough(ts::Node const& statement) const
{
    auto const id = nodeId(statement);
    if (auto const found = exitCache_.find(id); found != exitCache_.end())
        return found->second;

    // Build the statement alone: control leaves it normally exactly when the frontier is not empty.
    Flow scratch(*this);
    scratch.elements_.resize(2);
    scratch.incoming_.assign(2, {});
    scratch.outgoing_.assign(2, {});
    scratch.edges_.clear();
    scratch.byNode_.clear();
    scratch.loops_.clear();
    auto const out = scratch.build(statement, {{.from = kEntry}});
    auto const result = !out.empty();
    exitCache_.emplace(id, result);

    return result;
}

std::vector<ts::Node>
Flow::loopsAround(ts::Node const& node) const
{
    auto const isInside = [&](ts::Node const& parent) {
        return parent != function_ && !(syntax::isFunctionLike(parent) && syntax::isEvaluatedByCall(parent, node));
    };

    return ts::views::ancestors(node)
        | std::views::take_while(isInside)
        | std::views::filter([](ts::Node const& parent) { return isLoop(parent.type()); })
        | std::ranges::to<std::vector>();
}

}  // namespace vibe::analysis
