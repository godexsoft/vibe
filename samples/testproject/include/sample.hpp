#pragma once

#include <cstddef>
#include <string_view>
#include <type_traits>

/** @file
 * @brief Public declarations for the documentation sample.
 * @see @ref sample_guide
 */

/** @def SAMPLE_DEFAULT_LIMIT
 * @brief Initial upper bound for a counter.
 */
#define SAMPLE_DEFAULT_LIMIT 100

/** @def SAMPLE_CLAMP
 * @brief Keep an amount below a configured upper bound.
 * @param value Amount to check.
 * @param upper Largest accepted amount.
 */
#define SAMPLE_CLAMP(value, upper) ((value) < (upper) ? (value) : (upper))

/** @brief Types and operations used throughout the sample.
 *
 * Start with @ref sample_guide or inspect @ref sample::Counter.
 */
namespace sample {

/** @brief States returned by a counter operation. */
enum class Status {
    ready,   ///< The counter can accept another value.
    full,    ///< The configured limit has been reached.
    invalid  ///< The requested value was outside the allowed range.
};

/** @brief A signed value stored by the sample API. */
using Value = int;

/** @brief Legacy name for the sample integer type. */
typedef Value LegacyValue;

/** @brief Current recommended limit for newly created counters. */
inline constexpr Value recommended_limit = SAMPLE_DEFAULT_LIMIT;

/** @brief A value that can be converted to the sample's integer type.
 * @tparam T Type checked by the constraint.
 */
template <typename T>
concept Countable = std::is_convertible_v<T, Value>;

/** @brief Describes an object that exposes its current value. */
class Readable {
public:
    virtual ~Readable() = default;

    /** @brief Return the current value. */
    virtual Value
    value() const = 0;
};

/** @brief A bounded counter with source-linked member documentation.
 *
 * The counter begins at zero and accepts positive increments. See
 * @ref sample::Counter::add for its range checks.
 *
 * @note This class is deliberately small enough to read in one sitting.
 * @anchor counter-details
 * @image html ../assets/flow.svg "Counter value flow" width=420px
 */
class Counter final : public Readable {
public:
    /** @brief Construct a counter with an upper bound.
     * @param limit Largest value accepted by @ref sample::Counter::add.
     * @pre The limit is positive.
     */
    explicit Counter(Value limit = SAMPLE_DEFAULT_LIMIT);

    /** @brief Add a positive amount without exceeding the limit.
     *
     * @param amount Positive amount to add.
     * @return `Status::ready` on success, `Status::full` if the value would
     * exceed the limit, or `Status::invalid` for a nonpositive amount.
     * @pre The counter has been constructed with a positive limit.
     * @post On success, @ref value returns the previous value plus `amount`.
     * @warning A rejected call leaves the stored value unchanged.
     * @retval Status::ready The amount was added.
     * @retval Status::full The amount would exceed the limit.
     * @retval Status::invalid The amount was not positive.
     * @invariant The stored value stays between zero and the limit.
     * @see @ref sample::Counter::reset
     * @code{.cpp}
     * // vibe: compile
     * sample::Counter counter{10};
     * auto result = counter.add(3);
     * @endcode
     */
    Status
    add(Value amount);

    /** @brief Add an amount, throwing when the counter rejects it.
     * @param amount Positive amount to add.
     * @return The new counter value.
     * @throws std::invalid_argument The amount is not positive.
     * @throws std::out_of_range The amount would exceed the counter's limit.
     * @note A rejected call leaves the counter value unchanged.
     * @code{.cpp}
     * // vibe: compile
     * sample::Counter counter{10};
     * auto value = counter.addOrThrow(3);
     * (void)value;
     * @endcode
     */
    Value
    addOrThrow(Value amount);

    /** @brief Clear the stored value.
     * @post @ref value returns zero.
     */
    void
    reset() noexcept;

    /** @copydoc sample::Readable::value */
    Value
    value() const override;

    /** @brief Return the configured upper bound. */
    Value
    limit() const noexcept;

    /** @brief Metadata used by clients that display a counter. */
    struct Label {
        std::string_view text;  ///< Human-readable display text.
    };

private:
    Value value_{};  ///< Current value.
    Value limit_;    ///< Maximum accepted value.
};

/** @brief A named pair of a status and a value. */
struct Result {
    Status status;  ///< Outcome of an operation.
    Value value;    ///< Value after the operation.
};

/** @brief Holds a value of an arbitrary type.
 * @tparam T Stored type.
 */
template <typename T>
struct ViewFor {
    T value;  ///< Stored value.
};

/** @brief View specialization for a sample counter. */
template <>
struct ViewFor<::sample::Counter> {
    Counter* counter;  ///< Counter observed by the view.
};

/** @brief A small union that demonstrates variant storage.
 *
 * The active member is selected by the caller.
 */
union RawValue {
    Value integer;   ///< Integer representation.
    float fraction;  ///< Floating-point representation.
};

/** @brief Apply an amount to a counter and return a snapshot.
 *
 * @param counter Counter to update.
 * @param amount Amount to add.
 * @return Status and current value after the attempt.
 * @see @ref sample::Counter::add
 * @note The returned value is a snapshot after the call.
 * @version 1.0
 * @since 1.0
 * @see sample::Counter::add, sample::Result
 */
Result
apply(Counter& counter, Value amount);

/** @brief Apply the default amount of one.
 * @param counter Counter to update.
 * @return Status and current value after the attempt.
 * @see @ref sample::apply
 */
Result
apply(Counter& counter);

/** @brief Require a positive amount for a counter.
 *
 * Use @link sample::Counter::add the counter operation @endlink when a status
 * result is preferable to an exception.
 *
 * @param amount Candidate amount.
 * @return The same amount if it is positive.
 * @exception std::invalid_argument The amount is not positive.
 * @pre The caller can handle an exception.
 */
Value
require_positive(Value amount);

/** @copybrief sample::require_positive */
Value
require_positive_legacy(Value amount);

/** @copydetails sample::require_positive */
Value
require_positive_checked(Value amount);

/** @brief Convert a supported arithmetic value into a counter amount.
 * @tparam T Source arithmetic type.
 * @param amount Value to convert.
 * @return An integer amount.
 */
template <Countable T>
Value
amount_of(T amount)
{
    return static_cast<Value>(amount);
}

/** @brief Old name for @ref sample::apply.
 * @deprecated Use @ref sample::apply instead.
 */
Result
apply_legacy(Counter& counter, Value amount);

}  // namespace sample
