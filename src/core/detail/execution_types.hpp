#pragma once

namespace vibe::core::detail {

/**
 * @brief Marks the current thread as running a task of `parallelForWorkers` for as long as it lives.
 */
class PoolTask {
public:
    PoolTask()
    {
        active = true;
    }

    PoolTask(PoolTask const&) = delete;
    PoolTask(PoolTask&&) = delete;
    PoolTask&
    operator=(PoolTask const&) = delete;
    PoolTask&
    operator=(PoolTask&&) = delete;

    ~PoolTask()
    {
        active = false;
    }

    /**
     * @brief Whether the current thread is running a task of `parallelForWorkers`.
     */
    [[nodiscard]] static bool
    isActive() noexcept
    {
        return active;
    }

private:
    static inline thread_local bool active{};
};

}  // namespace vibe::core::detail
