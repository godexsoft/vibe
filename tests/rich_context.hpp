#pragma once

#include "core/types.hpp"
#include "render/serialization.hpp"  // IWYU pragma: keep

#include <string>

namespace vibe::testing {

/**
 * @brief Source that uses most of what the model can hold.
 */
inline constexpr auto kRichSource = R"CPP(
#include "missing.hpp"
#define ANSWER(x) (42 + (x))
/** @brief Outer. @see api::Box */
namespace api {
inline namespace v1 {}
namespace alias = api;
using namespace v1;
/// Colors.
enum class Color : int { Red = 1, /**< Warm. */ Blue };
template <class T> concept Sized = requires(T t) { sizeof(t); };
/**
 * @brief A box.
 * @tparam T The value type.
 * @code
 * Box<int> box;
 * @endcode
 */
template <class T, int N = 3> requires Sized<T>
class Box : public Base<T>, private Other {
public:
    /** @brief Runs. @param[in] value The value. @return Nothing. @throws Error Sometimes. */
    [[nodiscard]] virtual int run(T const& value, int = 1) const noexcept = 0;
    Box(Box const&) = delete;
    explicit Box(T&&);
    ~Box();
    operator bool() const;
    /** @name Group @{ */
    void first();
    void second();
    /** @} */
protected:
    union { int a; float b; };
    T value_{};
    static constexpr int kCount = N;
};
using Boxes = Box<Box<int>>;
template <class T> using Pointer = T*;
int variadic(char const* format, ...);
auto trailing() -> decltype(1);
}
template <class T, int N> int api::Box<T, N>::run(T const& value, int) const noexcept { return ANSWER(1); }
extern int counter;
)CPP";

/**
 * @brief Everything a context tells spells, for comparing two of them.
 */
inline std::string
jsonOf(Context const& context)
{
    return inja::json(context).dump();
}

}  // namespace vibe::testing
