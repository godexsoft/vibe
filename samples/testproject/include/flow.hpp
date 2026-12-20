#pragma once

#include "sample.hpp"

#include <array>
#include <concepts>
#include <cstddef>
#include <functional>
#include <string_view>
#include <vector>

/**
 * @file
 * @brief Counter workflows with two class hierarchies and a visible call chain.
 */

/**
 * @brief Compose counter operations as steps and plans.
 */
namespace sample::flow {

/**
 * @brief Read the counter without changing it.
 * @param counter Counter to inspect.
 * @return The current value with a ready status.
 */
Result
snapshot(Counter const& counter);

/**
 * @brief Validate an amount before applying it to a counter.
 * @param counter Counter to update.
 * @param amount Positive amount to add.
 * @return The operation's status and resulting value.
 * @exception std::invalid_argument The amount is not positive.
 * @callgraph
 */
Result
checkedApply(Counter& counter, Value amount);

/**
 * @brief A named operation in a counter workflow.
 */
class Step {
public:
    virtual ~Step() = default;

    /**
     * @brief Run the operation on a counter.
     * @param counter Counter to update.
     * @return The operation's status and resulting value.
     */
    virtual Result
    applyTo(Counter& counter) const = 0;

    /**
     * @brief Return the operation's display name.
     */
    virtual std::string_view
    name() const noexcept = 0;
};

/**
 * @brief A step with a stored amount, shared by several concrete operations.
 */
class Adjustment : public Step {
public:
    /**
     * @brief Store the amount used by a derived step.
     * @param amount Positive amount to apply.
     */
    explicit Adjustment(Value amount)
        : amount_(amount)
    {
    }

protected:
    Value amount_;  ///< Amount supplied by the caller.
};

/**
 * @brief Add a fixed amount to a counter.
 */
class Increase final : public Adjustment {
public:
    using Adjustment::Adjustment;

    /**
     * @brief Apply the stored amount.
     * @param counter Counter to update.
     * @return The operation's result.
     */
    Result
    applyTo(Counter& counter) const override;

    /**
     * @brief Return the name `increase`.
     */
    std::string_view
    name() const noexcept override;
};

/**
 * @brief Multiply an amount before adding it to a counter.
 */
class Amplify final : public Adjustment {
public:
    /**
     * @brief Store an amount and a multiplication factor.
     * @param amount Base amount.
     * @param factor Number of times to add the base amount.
     */
    Amplify(Value amount, Value factor)
        : Adjustment(amount)
        , factor_(factor)
    {
    }

    /**
     * @brief Apply the multiplied amount.
     * @param counter Counter to update.
     * @return The operation's result.
     */
    Result
    applyTo(Counter& counter) const override;

    /**
     * @brief Return the name `amplify`.
     */
    std::string_view
    name() const noexcept override;

private:
    Value factor_;  ///< Multiplier for the base amount.
};

/**
 * @brief Reset a counter without adding an amount.
 */
class Reset final : public Step {
public:
    /**
     * @brief Clear the counter and return its new value.
     * @param counter Counter to clear.
     * @return A ready result with value zero.
     */
    Result
    applyTo(Counter& counter) const override;

    /**
     * @brief Return the name `reset`.
     */
    std::string_view
    name() const noexcept override;
};

/**
 * @brief A strategy that runs a sequence of counter operations.
 */
class Plan {
public:
    virtual ~Plan() = default;

    /**
     * @brief Execute the plan.
     * @param counter Counter to update.
     * @return The final operation's result.
     */
    virtual Result
    execute(Counter& counter) const = 0;
};

/**
 * @brief A plan whose amounts are known at compile time as an array extent.
 * @tparam N Number of amounts in the plan.
 */
template <std::size_t N>
class FixedPlan final : public Plan {
public:
    /**
     * @brief Store the amounts to apply in order.
     * @param amounts Positive amounts to add.
     */
    explicit FixedPlan(std::array<Value, N> amounts)
        : amounts_(amounts)
    {
    }

    /**
     * @brief Apply every stored amount.
     * @param counter Counter to update.
     * @return The last result, or a snapshot for an empty plan.
     */
    Result
    execute(Counter& counter) const override
    {
        auto result = snapshot(counter);
        for (auto amount : amounts_)
            result = checkedApply(counter, amount);
        return result;
    }

private:
    std::array<Value, N> amounts_;  ///< Values in execution order.
};

/**
 * @brief A plan that can collect different kinds of steps at runtime.
 * The caller keeps each step alive while the plan is executed.
 */
class DynamicPlan final : public Plan {
public:
    /**
     * @brief Append a step without copying it.
     * @param step Step that outlives this plan's execution.
     */
    void
    add(Step const& step);

    /**
     * @brief Run each step in insertion order.
     * @param counter Counter to update.
     * @return The last result, or a snapshot for an empty plan.
     */
    Result
    execute(Counter& counter) const override;

private:
    std::vector<std::reference_wrapper<Step const>> steps_;  ///< Borrowed steps.
};

/**
 * @brief An object that can execute a plan on a counter.
 * @tparam T Plan type being checked.
 */
template <typename T>
concept Executable = requires(T const& plan, Counter& counter) {
    { plan.execute(counter) } -> std::same_as<Result>;
};

/**
 * @brief Run a concrete plan while preserving its type.
 * @tparam T A type satisfying Executable.
 * @param counter Counter to update.
 * @param plan Plan to execute.
 * @return The final result.
 */
template <Executable T>
Result
run(Counter& counter, T const& plan)
{
    return plan.execute(counter);
}

/**
 * @brief Apply any number of countable amounts in order.
 * @tparam Amounts Types convertible to a counter value.
 * @param counter Counter to update.
 * @param amounts Amounts to add from left to right.
 * @return The last result, or a snapshot when no amounts are given.
 */
template <Countable... Amounts>
Result
applySequence(Counter& counter, Amounts... amounts)
{
    auto result = snapshot(counter);
    ((result = checkedApply(counter, amount_of(amounts))), ...);
    return result;
}

/**
 * @brief Compose a dynamic plan and a fixed plan for the demo.
 * @param counter Counter to update.
 * @param amount Positive base amount for the steps.
 * @return The final value after both plans.
 * @callgraph
 * @code{.cpp}
 * // vibe: compile
 * sample::Counter counter{20};
 * auto result = sample::flow::runDemonstration(counter, 2);
 * (void)result;
 * @endcode
 */
Result
runDemonstration(Counter& counter, Value amount);

}  // namespace sample::flow
