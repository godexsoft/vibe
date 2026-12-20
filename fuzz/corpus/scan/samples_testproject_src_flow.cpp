#include "../include/flow.hpp"

namespace sample::flow {

Result
snapshot(Counter const& counter)
{
    return {Status::ready, counter.value()};
}

Result
checkedApply(Counter& counter, Value amount)
{
    return apply(counter, require_positive(amount));
}

Result
Increase::applyTo(Counter& counter) const
{
    return checkedApply(counter, amount_);
}

std::string_view
Increase::name() const noexcept
{
    return "increase";
}

Result
Amplify::applyTo(Counter& counter) const
{
    return checkedApply(counter, amount_ * factor_);
}

std::string_view
Amplify::name() const noexcept
{
    return "amplify";
}

Result
Reset::applyTo(Counter& counter) const
{
    counter.reset();
    return snapshot(counter);
}

std::string_view
Reset::name() const noexcept
{
    return "reset";
}

void
DynamicPlan::add(Step const& step)
{
    steps_.push_back(std::cref(step));
}

Result
DynamicPlan::execute(Counter& counter) const
{
    auto result = snapshot(counter);
    for (auto const& step : steps_)
        result = step.get().applyTo(counter);
    return result;
}

Result
runDemonstration(Counter& counter, Value amount)
{
    Increase first{amount};
    Amplify second{1, 2};
    DynamicPlan dynamic;
    dynamic.add(first);
    dynamic.add(second);
    auto result = run(counter, dynamic);
    if (result.status != Status::ready)
        return result;

    result = applySequence(counter, 1, 1);
    if (result.status != Status::ready)
        return result;

    FixedPlan<2> fixed{{1, 1}};
    return run(counter, fixed);
}

}  // namespace sample::flow
