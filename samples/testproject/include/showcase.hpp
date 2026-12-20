#pragma once

#include <string_view>
#include <type_traits>

/** @file
 * @brief Additional C++ declarations for checking the generated site.
 */

/** @defgroup sample_showcase Showcase API
 * @brief Small declarations that exercise the different API page layouts.
 */

/** @brief Declarations chosen to exercise different documentation layouts.
 *
 * Browse the nested namespace and the records below to compare short and long
 * descriptions, inheritance, access levels, and template information.
 */
namespace sample::showcase {

/** @brief A nested namespace with a short description. */
namespace nested {

/** @brief A record with no members or detailed description. */
struct EmptyTag {};

}  // namespace nested

// The namespace and record intentionally have no doc comment so their
// generated descriptors exercise the missing-documentation state.
namespace undocumented {

struct Marker {};

}  // namespace undocumented

/** @brief A brief-only class with no member functions. */
class BriefOnly {
public:
    int value{};  ///< The stored value.
};

/** @brief A pair of values with a longer description.
 *
 * The fields are public so this record can also exercise the field listing.
 * Its description occupies more than one paragraph.
 *
 * The record can be copied without any special handling.
 *
 * ```cpp
 * // vibe: compile
 * int main() {
 *     sample::showcase::Pair pair{1, 2};
 *     return pair.first + pair.second == 3 ? 0 : 1;
 * }
 * ```
 */
struct Pair {
    int first;   ///< First value.
    int second;  ///< Second value.
};

/** @brief An unscoped state with an explicit underlying type. */
enum State : unsigned {
    waiting = 0,  ///< No work is pending.
    running = 1,  ///< Work is in progress.
};

/** @brief A scoped choice used by the showcase. */
enum class Choice : unsigned {
    first,   ///< Use the first value.
    second,  ///< Use the second value.
};

/** @brief A readable name for an item. */
using Name = std::string_view;

/** @brief A pointer to an arbitrary type.
 * @tparam T Pointed-to type.
 */
template <typename T>
using Pointer = T*;

/** @brief A count using traditional typedef syntax. */
typedef unsigned Count;

/** @brief The usual number of items in a new collection. */
inline constexpr Count default_count = 3;

/** @brief A type that can be used in arithmetic operations.
 * @tparam T Type being checked.
 */
template <typename T>
concept Arithmetic = std::is_arithmetic_v<T>;

/** @brief Select the stored value type.
 * @tparam T Source type.
 */
template <typename T>
struct ValueType {
    using type = T;  ///< The source type itself.
};

/** @brief Select the value type when the source is a pointer.
 * @tparam T Pointed-to type.
 */
template <typename T>
struct ValueType<T*> {
    using type = T;  ///< The pointed-to type.
};

/** @brief A small abstract interface. */
class Sized {
public:
    virtual ~Sized() = default;

    /** @brief Get the current size.
     * @return The size as an integer.
     */
    virtual int
    size() const = 0;
};

struct Inspector;

/** @brief A concrete object with several kinds of members.
 *
 * The public interface is kept compact. Protected and private members can be
 * revealed with the visibility control on the generated page.
 * @ingroup sample_showcase
 */
class Widget final : public Sized {
public:
    /** @brief Create a widget.
     * @param value Initial value.
     */
    explicit Widget(int value);

    /** @brief Get the current size.
     * @return The current value.
     */
    int
    size() const override;

    /// @name Value access
    /// @{
    /** @brief Read the value from an lvalue.
     * @return The current value.
     */
    int
    value() const&;

    /** @brief Move the value from an rvalue.
     * @return The current value.
     */
    int
    value() &&;
    /// @}

    /** @brief Maximum number of visible flags. */
    static constexpr unsigned max_flags = 7;

    friend struct Inspector;

protected:
    int protected_value{};  ///< A value visible to derived records.

private:
    unsigned flags_ : 3 {};  ///< Packed private flags.
    int value_{};            ///< The current value.
};

/** @brief Read a widget's private state for the friend example. */
struct Inspector {
    /** @brief Return the widget's private flag count.
     * @param widget Widget to inspect.
     * @return The stored flags.
     */
    static unsigned
    flags(Widget const& widget)
    {
        return widget.flags_;
    }
};

/** @brief Store one of two primitive values. */
union Payload {
    int integer;    ///< Integer representation.
    float decimal;  ///< Floating point representation.
};

/** @brief Include fields injected by an anonymous union. */
struct Packet {
    union {
        int code;     ///< Numeric code.
        char marker;  ///< Single-character marker.
    };
};

/** @brief Add an amount to the value of a widget.
 * @param widget Source widget.
 * @param amount Amount to add.
 * @return The sum.
 * @ingroup sample_showcase
 */
int
combine(Widget const& widget, int amount);

/** @brief Scale a number by a factor.
 * @tparam T Arithmetic value type.
 * @param value Value to scale.
 * @param factor Scaling factor.
 * @return The scaled value.
 */
template <Arithmetic T>
T
scale(T value, T factor)
{
    return value * factor;
}

}  // namespace sample::showcase
