#pragma once

#include <algorithm>
#include <cassert>
#include <concepts>
#include <cstddef>
#include <functional>
#include <iterator>
#include <optional>
#include <ranges>
#include <type_traits>
#include <utility>

// Dereferencing these iterators is valid only before their end sentinel.
// NOLINTBEGIN(bugprone-unchecked-optional-access)

/**
 * @brief Range adaptors and pipeable terminal operations missing from the standard library in use.
 *
 * Terminals end a pipeline: `nodes | std::views::filter(p) | ranges::first`.
 */
namespace vibe::util::ranges {
namespace detail {

template <typename T>
inline constexpr bool isOptional = false;

template <typename T>
inline constexpr bool isOptional<std::optional<T>> = true;

/**
 * @brief Pipeable terminal operation, applied as `range | terminal`.
 */
template <typename F>
struct Terminal {
    F apply;

    template <std::ranges::input_range R>
        requires std::invocable<F const&, R>
    friend constexpr decltype(auto)
    operator|(R&& range, Terminal const& terminal)
    {
        return std::invoke(terminal.apply, std::forward<R>(range));
    }

    template <std::ranges::input_range R>
        requires std::invocable<F&&, R>
    friend constexpr decltype(auto)
    operator|(R&& range, Terminal&& terminal)
    {
        return std::invoke(std::move(terminal).apply, std::forward<R>(range));
    }
};

template <typename F>
Terminal(F) -> Terminal<F>;

}  // namespace detail

/**
 * @brief A view of the engaged values of a range of std::optional, computing each element once.
 *
 * @tparam V An input view whose elements are std::optional
 */
template <std::ranges::input_range V>
    requires std::ranges::view<V> && detail::isOptional<std::remove_cvref_t<std::ranges::range_reference_t<V>>>
class CompactView : public std::ranges::view_interface<CompactView<V>> {
public:
    /**
     * @brief The unwrapped element type.
     */
    using Value = std::remove_cvref_t<std::ranges::range_reference_t<V>>::value_type;

    /**
     * @brief Iterates the engaged values of the underlying view.
     */
    class Iterator {
    public:
        /**
         * @brief Each element is read once.
         */
        using iterator_concept = std::input_iterator_tag;

        /**
         * @brief The element type.
         */
        using value_type = Value;

        /**
         * @brief The distance type required by the iterator concepts.
         */
        using difference_type = std::ptrdiff_t;

        /**
         * @brief Creates an exhausted iterator.
         */
        Iterator() = default;

        /**
         * @brief Starts iterating at the first engaged element at or after @p current.
         *
         * @param current The position in the underlying view
         * @param end The end of the underlying view
         */
        Iterator(std::ranges::iterator_t<V> current, std::ranges::sentinel_t<V> end)
            : current_(std::move(current))
            , end_(std::move(end))
        {
            satisfy();
        }

        /**
         * @brief Returns the current value.
         *
         * @return The unwrapped value, valid until the iterator advances
         */
        Value const&
        operator*() const
        {
            assert(value_.has_value());
            return *value_;
        }

        /**
         * @brief Advances to the next engaged element.
         *
         * @return This iterator
         */
        Iterator&
        operator++()
        {
            ++current_;
            satisfy();

            return *this;
        }

        /**
         * @brief Advances to the next engaged element.
         */
        void
        operator++(int)
        {
            ++*this;
        }

        /**
         * @brief Checks whether the iteration is finished.
         *
         * @param iterator The iterator to check
         * @return Whether no engaged elements remain
         */
        friend bool
        operator==(Iterator const& iterator, std::default_sentinel_t)
        {
            return not iterator.value_.has_value();
        }

    private:
        void
        satisfy()
        {
            for (; current_ != end_; ++current_) {
                if (auto item = *current_; item.has_value()) {
                    value_.emplace(std::move(*item));
                    return;
                }
            }

            value_.reset();
        }

    private:
        std::ranges::iterator_t<V> current_;
        std::ranges::sentinel_t<V> end_;
        std::optional<Value> value_;
    };

    /**
     * @brief Creates an empty view.
     */
    CompactView() = default;

    /**
     * @brief Wraps a view of optionals.
     *
     * @param base The view to unwrap
     */
    explicit CompactView(V base)
        : base_(std::move(base))
    {
    }

    /**
     * @brief Starts iterating the underlying view.
     *
     * @return An iterator at the first engaged element
     */
    Iterator
    begin()
    {
        return Iterator(std::ranges::begin(base_), std::ranges::end(base_));
    }

    /**
     * @brief Marks the end of the view.
     *
     * @return The sentinel
     */
    [[nodiscard]] std::default_sentinel_t
    end() const
    {
        return {};
    }

private:
    V base_;
};

/**
 * @brief Deduces the underlying view type from a range.
 *
 * @tparam R A viewable range of std::optional
 */
template <typename R>
CompactView(R&&) -> CompactView<std::views::all_t<R>>;

/**
 * @brief The range adaptor closure behind `compact`.
 */
struct CompactFn : std::ranges::range_adaptor_closure<CompactFn> {
    /**
     * @brief Adapts a range of optionals.
     *
     * @tparam R A viewable range of std::optional
     * @param range The range to unwrap
     * @return A CompactView over @p range
     */
    template <std::ranges::viewable_range R>
    constexpr auto
    operator()(R&& range) const
    {
        return CompactView(std::views::all(std::forward<R>(range)));
    }
};

/**
 * @brief Drops empty optionals and unwraps the rest.
 */
inline constexpr CompactFn compact{};

/**
 * @brief `transform(f) | compact` with a single evaluation of `f` per element.
 */
inline constexpr auto filterMap = [](auto f) { return std::views::transform(std::move(f)) | compact; };

/**
 * @brief Ends a pipeline with its first element, as `std::optional`.
 */
inline constexpr detail::Terminal first{
    []<std::ranges::input_range R>(R&& range) {
        using Value = std::ranges::range_value_t<R>;
        auto const it = std::ranges::begin(range);

        return it == std::ranges::end(range) ? std::optional<Value>{} : std::optional<Value>{*it};
    },
};

/**
 * @brief Ends a pipeline with its last element, as `std::optional`.
 */
inline constexpr detail::Terminal last{
    []<std::ranges::input_range R>(R&& range) {
        std::optional<std::ranges::range_value_t<R>> result;
        for (auto&& item : range)
            result.emplace(std::forward<decltype(item)>(item));

        return result;
    },
};

/**
 * @brief Ends a pipeline with a left fold `f(f(init, x0), x1)...`, moving the accumulator through each step.
 */
inline constexpr auto fold = [](auto init, auto f) {
    return detail::Terminal{
        [init = std::move(init), f = std::move(f)]<std::ranges::input_range R>(R&& range) mutable {
            auto accumulator = std::move(init);
            for (auto&& item : range) {
                accumulator = std::invoke(f, std::move(accumulator), std::forward<decltype(item)>(item));
            }

            return accumulator;
        },
    };
};

/**
 * @brief Ends a pipeline with whether any element satisfies a predicate.
 */
inline constexpr auto any = [](auto predicate) {
    return detail::Terminal{
        [predicate = std::move(predicate)]<std::ranges::input_range R>(R&& range) {
            return std::ranges::any_of(range, predicate);
        },
    };
};

/**
 * @brief Ends a pipeline with whether every element satisfies a predicate.
 */
inline constexpr auto all = [](auto predicate) {
    return detail::Terminal{
        [predicate = std::move(predicate)]<std::ranges::input_range R>(R&& range) {
            return std::ranges::all_of(range, predicate);
        },
    };
};

/**
 * @brief Ends a pipeline with whether no element satisfies a predicate.
 */
inline constexpr auto none = [](auto predicate) {
    return detail::Terminal{
        [predicate = std::move(predicate)]<std::ranges::input_range R>(R&& range) {
            return std::ranges::none_of(range, predicate);
        },
    };
};

/**
 * @brief Ends a pipeline by applying `f` (`T -> std::expected<void, E>`) to each element, stopping at the first error.
 */
inline constexpr auto tryEach = [](auto f) {
    return detail::Terminal{
        [f = std::move(f)]<std::ranges::input_range R>(R&& range) {
            using Result = std::invoke_result_t<decltype(f) const&, std::ranges::range_reference_t<R>>;
            for (auto&& item : range) {
                if (auto result = std::invoke(f, std::forward<decltype(item)>(item)); not result.has_value())
                    return result;
            }

            return Result{};
        },
    };
};

/**
 * @brief Ends a pipeline with whether it has no elements.
 */
inline constexpr detail::Terminal empty{
    []<std::ranges::input_range R>(R&& range) { return std::ranges::begin(range) == std::ranges::end(range); },
};

}  // namespace vibe::util::ranges
// NOLINTEND(bugprone-unchecked-optional-access)
