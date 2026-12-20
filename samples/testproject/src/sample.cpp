#include "../include/sample.hpp"

#include <stdexcept>

namespace sample {

Counter::Counter(Value limit)
    : limit_(limit > 0 ? limit : 1)
{
}

Status
Counter::add(Value amount)
{
    if (amount <= 0)
        return Status::invalid;
    if (amount > limit_ - value_)
        return Status::full;
    value_ += amount;
    return Status::ready;
}

Value
Counter::addOrThrow(Value amount)
{
    auto const status = add(amount);
    if (status == Status::invalid)
        throw std::invalid_argument("amount must be positive");
    if (status == Status::full)
        throw std::out_of_range("amount exceeds counter limit");
    return value_;
}

void
Counter::reset() noexcept
{
    value_ = 0;
}

Value
Counter::value() const
{
    return value_;
}

Value
Counter::limit() const noexcept
{
    return limit_;
}

//! [sample-apply]
Result
apply(Counter& counter)
{
    return apply(counter, 1);
}
Result
apply(Counter& counter, Value amount)
{
    auto const status = counter.add(amount);
    return {status, counter.value()};
}
//! [sample-apply]

Result
apply_legacy(Counter& counter, Value amount)
{
    return apply(counter, amount);
}

Value
require_positive(Value amount)
{
    if (amount <= 0)
        throw std::invalid_argument("amount must be positive");
    return amount;
}

Value
require_positive_legacy(Value amount)
{
    return require_positive(amount);
}

Value
require_positive_checked(Value amount)
{
    return require_positive(amount);
}

}  // namespace sample
