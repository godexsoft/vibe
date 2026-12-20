#include "flow.hpp"
#include "meta.hpp"
#include "sample.hpp"

#include <iostream>
#include <tuple>

/** @brief Run the sample counter and display its result.
 * @code{.cpp}
 * // vibe: compile
 * sample::Counter counter{5};
 * auto result = counter.add(2);
 * (void)result;
 * @endcode
 * @return Zero when the operation succeeds.
 */
int
main()
{
    sample::Counter counter{10};
    auto const result = sample::apply(counter, 3);
    std::cout << "value=" << result.value << '\n';
    sample::Counter workflow{20};
    auto const workflowResult = sample::flow::runDemonstration(workflow, 2);
    constexpr auto projected = sample::meta::projectAndSum<4>(std::tuple{1, 2L, 3u}, [](auto value) {
        return static_cast<sample::Value>(value * 2);
    });
    static_assert(projected.second == 12);
    std::cout << "workflow=" << workflowResult.value << '\n';
    return result.status == sample::Status::ready
            && workflowResult.status == sample::Status::ready
            && workflowResult.value == 8
            && projected.second == 12
        ? 0
        : 1;
}
