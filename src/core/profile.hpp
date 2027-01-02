#pragma once

#include <chrono>
#include <string_view>

/**
 * @brief Opt-in timing of Vibe's pipeline stages.
 */
namespace vibe::core::profile {

/**
 * @brief Whether stage timings are collected: true when the `VIBE_PROFILE` environment variable is set.
 *
 * @return Whether profiling is on
 */
[[nodiscard]] bool
isEnabled();

/**
 * @brief Adds time spent in a stage. Safe to call from any thread.
 *
 * Stages that run on several threads add up CPU time across them, so their total can exceed the wall time.
 *
 * @param stage The stage name, a string literal
 * @param seconds The time to add
 */
void
add(std::string_view stage, double seconds);

/**
 * @brief Prints every stage's total time and call count to stderr, then clears them. Prints nothing without stages.
 *
 * @param title The heading of the report
 */
void
report(std::string_view title);

/**
 * @brief Adds the time between its construction and destruction to a stage when profiling is on.
 */
class Timer {
public:
    /**
     * @brief Starts timing a stage.
     *
     * @param stage The stage name, a string literal that outlives the timer
     */
    explicit Timer(std::string_view stage);

    /**
     * @brief Adds the elapsed time to the stage.
     */
    ~Timer();

    Timer(Timer const&) = delete;
    Timer&
    operator=(Timer const&) = delete;

private:
    std::string_view stage_;
    std::chrono::steady_clock::time_point start_;
    bool enabled_;
};

}  // namespace vibe::core::profile
