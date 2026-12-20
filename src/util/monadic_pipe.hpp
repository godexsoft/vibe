#pragma once

#include <fn/and_then.hpp>
#include <fn/filter.hpp>
#include <fn/functor.hpp>
#include <fn/inspect.hpp>
#include <fn/inspect_error.hpp>
#include <fn/or_else.hpp>
#include <fn/transform.hpp>
#include <fn/transform_error.hpp>

#include <concepts>
#include <expected>
#include <functional>
#include <optional>
#include <type_traits>
#include <utility>

namespace vibe::util::detail {

template <typename T>
inline constexpr bool isStdExpected = false;

template <typename T, typename E>
inline constexpr bool isStdExpected<std::expected<T, E>> = true;

template <typename T>
inline constexpr bool isStdOptional = false;

template <typename T>
inline constexpr bool isStdOptional<std::optional<T>> = true;

}  // namespace vibe::util::detail

/**
 * @brief libfn, extended so its operations pipe over std::optional and std::expected.
 */
namespace fn {

/**
 * @brief Applies a libfn operation such as `fn::and_then` to a std::optional or std::expected.
 *
 * The right operand is a libfn functor, so ADL finds this overload wherever this header is included.
 * `fn::filter` is supported on std::optional; `fn::transform_error` and `fn::inspect_error` on std::expected.
 *
 * @tparam Result The std::optional or std::expected type
 * @tparam Operation The libfn operation tag
 * @tparam Callback The callback given to the operation
 * @param result The value to operate on
 * @param operation The operation and its callback
 * @return The result of the operation, of the type the matching member function returns
 */
template <typename Result, typename Operation, typename Callback>
    requires(vibe::util::detail::isStdExpected<std::remove_cvref_t<Result>>
             || vibe::util::detail::isStdOptional<std::remove_cvref_t<Result>>)
    && (std::same_as<Operation, and_then_t>
        || std::same_as<Operation, or_else_t>
        || std::same_as<Operation, transform_t>
        || std::same_as<Operation, inspect_t>
        || (vibe::util::detail::isStdOptional<std::remove_cvref_t<Result>> && std::same_as<Operation, filter_t>)
        || (vibe::util::detail::isStdExpected<std::remove_cvref_t<Result>>
            && (std::same_as<Operation, transform_error_t> || std::same_as<Operation, inspect_error_t>)))
[[nodiscard]] constexpr decltype(auto)
operator|(Result&& result, functor<Operation, Callback> operation)
{
    auto&& callback = fn::get<0>(std::move(operation.data));

    return [&](auto&& callback) -> decltype(auto) {
        using Value = std::remove_cvref_t<Result>::value_type;
        if constexpr (std::same_as<Operation, and_then_t>) {
            return std::forward<Result>(result).and_then(std::forward<decltype(callback)>(callback));
        } else if constexpr (std::same_as<Operation, or_else_t>) {
            return std::forward<Result>(result).or_else(std::forward<decltype(callback)>(callback));
        } else if constexpr (std::same_as<Operation, transform_t>) {
            return std::forward<Result>(result).transform(std::forward<decltype(callback)>(callback));
        } else if constexpr (std::same_as<Operation, transform_error_t>) {
            return std::forward<Result>(result).transform_error(std::forward<decltype(callback)>(callback));
        } else if constexpr (std::same_as<Operation, filter_t>) {
            using Optional = std::remove_cvref_t<Result>;
            if (result.has_value()
                && not std::invoke(std::forward<decltype(callback)>(callback), *std::as_const(result)))
                return Optional{};

            return Optional{std::forward<Result>(result)};
        } else if constexpr (std::same_as<Operation, inspect_error_t>) {
            if (not result.has_value()) {
                std::invoke(std::forward<decltype(callback)>(callback), std::as_const(result).error());
            }

            return std::forward<Result>(result);
        } else {
            if (result.has_value()) {
                if constexpr (std::is_void_v<Value>) {
                    std::invoke(std::forward<decltype(callback)>(callback));
                } else {
                    std::invoke(std::forward<decltype(callback)>(callback), *std::as_const(result));
                }
            }

            return std::forward<Result>(result);
        }
    }(std::forward<decltype(callback)>(callback));
}

/**
 * @brief Applies `fn::filter(predicate, onError)` to a std::expected.
 *
 * @tparam Result The std::expected type
 * @tparam Predicate A predicate taking the value
 * @tparam OnError A callable taking the value and returning an error
 * @param result The value to filter
 * @param operation The predicate and error callable
 * @return @p result if it holds an error or its value satisfies the predicate, otherwise `onError(value)` as the error
 */
template <typename Result, typename Predicate, typename OnError>
    requires vibe::util::detail::isStdExpected<std::remove_cvref_t<Result>>
[[nodiscard]] constexpr std::remove_cvref_t<Result>
operator|(Result&& result, functor<filter_t, Predicate, OnError> operation)
{
    auto&& predicate = fn::get<0>(std::move(operation.data));
    auto&& onError = fn::get<1>(std::move(operation.data));

    return [&](auto&& predicate, auto&& onError) -> std::remove_cvref_t<Result> {
        using Expected = std::remove_cvref_t<Result>;
        if (result.has_value()
            && not std::invoke(std::forward<decltype(predicate)>(predicate), *std::as_const(result))) {
            return Expected{
                std::unexpect,
                std::invoke(std::forward<decltype(onError)>(onError), *std::as_const(result)),
            };
        }

        return Expected{std::forward<Result>(result)};
    }(std::forward<decltype(predicate)>(predicate), std::forward<decltype(onError)>(onError));
}

}  // namespace fn
