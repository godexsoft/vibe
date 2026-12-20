#pragma once

#include "analysis/node_key.hpp"
#include "util/treesitter_node.hpp"

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace vibe::analysis {

/**
 * @brief The statement-level control flow of one function or lambda body.
 *
 * Elements are simple statements and branch conditions; edges carry the branch value when they leave a
 * condition. Loops have back edges, `return`, `throw`, and calls that never return lead to the exit,
 * and each lambda body is a flow of its own. Expressions inside a statement are not split.
 * @ingroup vibe_analysis
 */
class Flow {
public:
    /**
     * @brief What an element of the graph stands for.
     */
    enum class Kind {
        /**
         * @brief Where every path starts.
         */
        Entry,
        /**
         * @brief Where returns, throws, and the end of the body lead.
         */
        Exit,
        /**
         * @brief A simple statement, or the initializer or update of a loop.
         */
        Statement,
        /**
         * @brief A branch condition; its outgoing edges carry the value it took.
         */
        Condition,
        /**
         * @brief A point where paths meet, such as the head of a `do` loop.
         */
        Join,
    };

    /**
     * @brief One step of the flow.
     */
    struct Element {
        /**
         * @brief What the element stands for.
         */
        Kind kind{};

        /**
         * @brief The statement or condition expression; the loop or try statement for joins.
         */
        ts::Node node;
    };

    /**
     * @brief A transition between two elements.
     */
    struct Edge {
        /**
         * @brief The element control leaves.
         */
        std::size_t from{};

        /**
         * @brief The element control reaches.
         */
        std::size_t to{};

        /**
         * @brief The value of `from`'s condition on this edge, when it is a branch.
         */
        std::optional<bool> value;

        /**
         * @brief Whether the edge is taken only by an exception, into a `catch` handler.
         */
        bool exceptional{};
    };

    /**
     * @brief What a spell's classifier says about an element or a branch.
     */
    enum class Verdict {
        /**
         * @brief The element neither establishes nor destroys the fact.
         */
        None,
        /**
         * @brief The element establishes the fact.
         */
        Gen,
        /**
         * @brief The element destroys the fact.
         */
        Kill,
    };

    /**
     * @brief The classifier's answer: the verdict and why.
     */
    struct Classification {
        /**
         * @brief Whether the element establishes the fact, destroys it, or does neither.
         */
        Verdict verdict{Verdict::None};

        /**
         * @brief A short reason shown to users, such as `PROJECT_EXPECT`.
         */
        std::string reason;
    };

    /**
     * @brief Classifies an element (`value` empty) or a branch edge leaving a condition (`value` set).
     */
    using Classifier = std::function<Classification(ts::Node const& node, Kind kind, std::optional<bool> value)>;

    /**
     * @brief Where a fact established by `holds` came from.
     */
    struct Gen {
        /**
         * @brief The statement or condition the classifier accepted.
         */
        ts::Node node;

        /**
         * @brief The classifier's reason.
         */
        std::string reason;

        /**
         * @brief The branch value, when the fact comes from a condition.
         */
        std::optional<bool> value;
    };

    /**
     * @brief The answer of `holds`.
     */
    struct Holds {
        /**
         * @brief How the fact stands before the node.
         *
         * `Guarded`: every path from the entry passes a gen after its last kill. `Unguarded`: a path
         * passes a kill. `Entry`: a path reaches the function's entry with neither. `Unreachable`: no
         * path reaches the node.
         */
        enum class Status {
            /**
             * @brief Every path passes a gen after its last kill.
             */
            Guarded,
            /**
             * @brief Some path passes a kill with no gen after it.
             */
            Unguarded,
            /**
             * @brief Some path reaches the start of the function with neither.
             */
            Entry,
            /**
             * @brief No path reaches the node.
             */
            Unreachable,
        };

        /**
         * @brief How the fact stands.
         */
        Status status{Status::Entry};

        /**
         * @brief The gens that guard the node, nearest first, when it is guarded.
         */
        std::vector<Gen> gens;
    };

    /**
     * @brief The answer of `reaching`: what can be in effect at a node on some path.
     */
    struct Reaching {
        /**
         * @brief The gens with a path to the node that passes no kill after them, nearest first.
         */
        std::vector<Gen> gens;

        /**
         * @brief Whether a path reaches the function's entry with neither a gen nor a kill.
         */
        bool entry{};

        /**
         * @brief Whether no path reaches the node at all.
         */
        bool unreachable{};
    };

    /**
     * @brief A condition known to hold at a node, from an enclosing branch or a preceding early exit.
     */
    struct Condition {
        /**
         * @brief The condition expression.
         */
        ts::Node node;

        /**
         * @brief The value the condition has at the node.
         */
        bool value{};

        /**
         * @brief Where it comes from: `if`, `else`, `while`, `for`, `&&`, `||`, `?:`, or `exit`.
         */
        std::string kind;
    };

    /**
     * @brief Builds the flow of a function definition or lambda expression.
     *
     * @param function The function or lambda
     * @param source The source text of its tree
     * @param isExitCall Whether a call expression never returns
     */
    Flow(ts::Node function, std::string_view source, std::function<bool(ts::Node const&)> isExitCall);

    /**
     * @brief The function or lambda the flow belongs to.
     *
     * @return The node
     */
    [[nodiscard]] ts::Node
    function() const;

    /**
     * @brief Every element; index 0 is the entry and index 1 the exit.
     *
     * @return The elements
     */
    [[nodiscard]] std::vector<Element> const&
    elements() const;

    /**
     * @brief The element that holds a node: the innermost statement or condition around it.
     *
     * @param node A node inside the function, but not inside a nested lambda
     * @return The element index, or nothing when the node is in no element
     */
    [[nodiscard]] std::optional<std::size_t>
    elementOf(ts::Node const& node) const;

    /**
     * @brief Whether a fact holds before a node on every path, as the classifier defines the fact.
     *
     * The search walks back from the node and stops at gens, so the classifier sees only the elements
     * and branches that can decide the answer.
     *
     * @param node The node
     * @param classify The classifier
     * @return How the fact stands, with the guarding gens
     */
    [[nodiscard]] Holds
    holds(ts::Node const& node, Classifier const& classify) const;

    /**
     * @brief Which paths a query follows.
     */
    struct Paths {
        /**
         * @brief Whether to follow the edges an exception takes into `catch` handlers.
         */
        bool exceptions{true};
    };

    /**
     * @brief Which gens can be in effect at a node: those with some path to it that passes no later kill.
     *
     * This is the "may" counterpart of `holds`. A kill ends only the path it lies on, so the search keeps
     * exploring the others; a gen likewise ends its path, so a gen hidden behind a nearer one is not listed.
     * Each element and branch is classified at most once.
     *
     * @param node The node
     * @param classify The classifier
     * @param paths Which paths to follow
     * @return The reaching gens and whether the function's entry is reached
     */
    [[nodiscard]] Reaching
    reaching(ts::Node const& node, Classifier const& classify, Paths paths) const;

    /**
     * @brief Expression evaluation order within one statement.
     * @param first The first expression
     * @param second The second expression
     * @return Before, after, exclusive, unordered, or unknown
     */
    [[nodiscard]] std::string_view
    order(ts::Node const& first, ts::Node const& second) const;

    /**
     * @brief Indices of events that may be last before a target within a statement.
     * @param target The expression being reached
     * @param events The event expressions
     * @return Zero-based indices of possible last events
     */
    [[nodiscard]] std::vector<std::size_t>
    latestBefore(ts::Node const& target, std::vector<ts::Node> const& events) const;

    /**
     * @brief Indices of events that may be final when the statement completes.
     * @param events The event expressions
     * @return Zero-based indices of possible final events
     */
    [[nodiscard]] std::vector<std::size_t>
    latest(std::vector<ts::Node> const& events) const;

    /**
     * @brief Conditions known at a node from enclosing branches, short-circuit operators, and early exits.
     *
     * @param node The node
     * @return The conditions, innermost first
     */
    [[nodiscard]] std::vector<Condition>
    conditionsAt(ts::Node const& node) const;

    /**
     * @brief Statements and conditions that run before a node on every path, nearest first.
     *
     * @param node The node
     * @return The dominating elements' nodes
     */
    [[nodiscard]] std::vector<ts::Node>
    before(ts::Node const& node) const;

    /**
     * @brief Statements and conditions that may run on some path from one node to another.
     *
     * @param from The earlier node
     * @param to The later node
     * @return The elements' nodes, in graph order
     */
    [[nodiscard]] std::vector<ts::Node>
    between(ts::Node const& from, ts::Node const& to) const;

    /**
     * @brief Whether control can leave a statement normally, rather than always returning, throwing, or breaking.
     *
     * @param statement A statement of this function
     * @return Whether some path falls through to the next statement
     */
    [[nodiscard]] bool
    canFallThrough(ts::Node const& statement) const;

    /**
     * @brief The loops around a node inside this function, innermost first.
     *
     * @param node The node
     * @return The loop statements
     */
    [[nodiscard]] std::vector<ts::Node>
    loopsAround(ts::Node const& node) const;

private:
    struct Dangling {
        std::size_t from{};
        std::optional<bool> value;
        bool exceptional{};
    };
    using Frontier = std::vector<Dangling>;

    struct Loop {
        Frontier breaks;
        Frontier continues;
        bool acceptsContinue{};
    };

    std::size_t
    add(Kind kind, ts::Node node, bool registerNode);

    void
    connect(Frontier const& from, std::size_t to);

    Frontier
    build(ts::Node statement, Frontier in);

    Frontier
    buildSequence(std::vector<ts::Node> const& statements, Frontier in);

    bool
    isExitStatement(ts::Node const& statement) const;

    void
    finish();

    ts::Node function_;
    std::string_view source_;
    std::function<bool(ts::Node const&)> isExitCall_;
    std::vector<Element> elements_;
    std::vector<Edge> edges_;
    std::vector<std::vector<std::size_t>> incoming_;
    std::vector<std::vector<std::size_t>> outgoing_;
    std::vector<bool> reachable_;
    NodeMap<std::size_t> byNode_;
    std::vector<Loop> loops_;
    mutable NodeMap<bool> exitCache_;
    mutable std::vector<std::size_t> idom_;
};

}  // namespace vibe::analysis
