#pragma once

#include <exec/static_thread_pool.hpp>
#include <exec/timed_thread_scheduler.hpp>
#include <strong_type/equality.hpp>
#include <strong_type/ostreamable.hpp>
#include <strong_type/type.hpp>

#include <cstddef>
#include <expected>
#include <functional>
#include <string>
#include <utility>

/**
 * @brief The execution resources every concurrent part of Vibe shares.
 * @ingroup vibe_core
 */
namespace vibe::core {

/**
 * @brief Why the execution context could not be configured, as the message shown to the user.
 */
using ExecutionError = strong::type<std::string, struct execution_error_t, strong::equality, strong::ostreamable>;

/**
 * @brief The worker count for a machine with @p hardwareThreads hardware threads: 80% of them, at least one.
 *
 * @param hardwareThreads The number of hardware threads, or 0 if unknown
 * @return The number of worker threads
 */
std::size_t
threadCountFor(std::size_t hardwareThreads);

/**
 * @brief The worker count used when none is configured: `threadCountFor` this machine's hardware threads.
 *
 * @return The default number of worker threads
 */
std::size_t
defaultThreadCount();

/**
 * @brief The process-wide thread pool and timer that run all of Vibe's concurrent work.
 *
 * The pool is created on first use with the configured size, or `defaultThreadCount()` if none was set.
 * Work runs on the pool; the timer only waits, so a delay never occupies a worker.
 */
class ExecutionContext {
public:
    /**
     * @brief The scheduler of the shared thread pool.
     */
    using PoolScheduler = decltype(std::declval<exec::static_thread_pool&>().get_scheduler());

    /**
     * @brief Sets the number of worker threads. Call it before anything uses the context.
     *
     * @param threads The number of worker threads, at least one
     * @return Nothing on success, or why the size cannot be used
     */
    static std::expected<void, ExecutionError>
    configure(std::size_t threads);

    /**
     * @brief The shared context, created on first use.
     *
     * @return The context
     */
    static ExecutionContext&
    getInstance();

    ExecutionContext(ExecutionContext const&) = delete;
    ExecutionContext(ExecutionContext&&) = delete;
    ExecutionContext&
    operator=(ExecutionContext const&) = delete;
    ExecutionContext&
    operator=(ExecutionContext&&) = delete;
    ~ExecutionContext() = default;

    /**
     * @brief The number of worker threads in the pool.
     *
     * @return The pool size
     */
    [[nodiscard]] std::size_t
    threadCount() const noexcept;

    /**
     * @brief Schedules work on the shared thread pool.
     *
     * @return The pool's scheduler
     */
    [[nodiscard]] PoolScheduler
    scheduler() noexcept;

    /**
     * @brief Schedules waits with `exec::schedule_after`; continue on `scheduler()` for real work.
     *
     * @return The timer's scheduler
     */
    [[nodiscard]] exec::timed_thread_scheduler
    timer() noexcept;

private:
    explicit ExecutionContext(std::size_t threads);

    std::size_t threads_;
    exec::static_thread_pool pool_;
    exec::timed_thread_context timer_;
};

/**
 * @brief How many workers `parallelForWorkers` uses for @p count tasks: at most one per pool thread.
 *
 * @param count The number of tasks
 * @return The number of workers, so worker indices lie in `[0, result)`
 */
std::size_t
parallelWorkerCount(std::size_t count);

/**
 * @brief Runs a task for every index in `[0, count)` on the shared pool, telling each task which worker runs it.
 *
 * A worker runs its tasks one after another, so state kept per worker index, such as a Lua state, needs no
 * locking. Tasks run in no particular order; if one throws, the first exception is rethrown once every task has
 * stopped. Called from a task that already runs on the pool, it runs the tasks in order on the calling thread as
 * worker 0 instead of waiting on the pool.
 *
 * @param count The number of tasks
 * @param task The work for one index, given the worker index and the task index
 */
void
parallelForWorkers(std::size_t count, std::function<void(std::size_t, std::size_t)> const& task);

/**
 * @brief Runs a task for every index in `[0, count)` on the shared pool and waits for all of them.
 *
 * Tasks run in no particular order. Each task must only touch state that belongs to its index.
 * If a task throws, the first exception is rethrown once every task has stopped. Called from a task that
 * already runs on the pool, it runs the tasks on the calling thread.
 *
 * @param count The number of tasks
 * @param task The work for one index
 */
void
parallelFor(std::size_t count, std::function<void(std::size_t)> const& task);

/**
 * @brief Whether a test holds for every index in `[0, count)`, running the tests like `parallelFor`.
 *
 * Once a test fails, no further ones start.
 *
 * @param count The number of tests
 * @param test The test for one index
 * @return Whether all tests held, also when there are none
 */
bool
isTrueForAll(std::size_t count, std::function<bool(std::size_t)> const& test);

}  // namespace vibe::core
