#include "core/execution.hpp"

#include "core/detail/execution_types.hpp"

#include <exec/static_thread_pool.hpp>
#include <exec/timed_thread_scheduler.hpp>
#include <stdexec/execution.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <ranges>
#include <thread>

namespace vibe::core {
namespace {

/**
 * @brief The size set by `configure`, or 0 for the default.
 */
std::atomic<std::size_t> gConfiguredThreads{0};

/**
 * @brief Set once the context exists, after which its size is fixed.
 */
std::atomic<bool> gContextCreated{false};

using detail::PoolTask;

}  // namespace

std::size_t
threadCountFor(std::size_t hardwareThreads)
{
    constexpr std::size_t kLoadFactorNumerator = 4;
    constexpr std::size_t kLoadFactorDenominator = 5;

    return std::max(1uz, hardwareThreads * kLoadFactorNumerator / kLoadFactorDenominator);
}

std::size_t
defaultThreadCount()
{
    return threadCountFor(std::thread::hardware_concurrency());
}

std::expected<void, ExecutionError>
ExecutionContext::configure(std::size_t threads)
{
    static constexpr auto kTheThreadCountMustBeAtLeast = "The thread count must be at least 1.";
    static constexpr auto kTheThreadPoolIsAlreadyRunningSet =
        "The thread pool is already running; set its size before using it.";

    if (threads == 0)
        return std::unexpected(ExecutionError{kTheThreadCountMustBeAtLeast});

    if (gContextCreated.load())
        return std::unexpected(ExecutionError{kTheThreadPoolIsAlreadyRunningSet});

    gConfiguredThreads.store(threads);

    return {};
}

ExecutionContext&
ExecutionContext::getInstance()
{
    static ExecutionContext instance = [] {
        gContextCreated.store(true);
        auto const configured = gConfiguredThreads.load();

        return ExecutionContext(configured != 0 ? configured : defaultThreadCount());
    }();

    return instance;
}

ExecutionContext::ExecutionContext(std::size_t threads)
    : threads_(threads)
    , pool_(static_cast<std::uint32_t>(threads))
{
}

std::size_t
ExecutionContext::threadCount() const noexcept
{
    return threads_;
}

ExecutionContext::PoolScheduler
ExecutionContext::scheduler() noexcept
{
    return pool_.get_scheduler();
}

exec::timed_thread_scheduler
ExecutionContext::timer() noexcept
{
    return timer_.get_scheduler();
}

std::size_t
parallelWorkerCount(std::size_t count)
{
    return std::min(count, ExecutionContext::getInstance().threadCount());
}

void
parallelForWorkers(std::size_t count, std::function<void(std::size_t, std::size_t)> const& task)
{
    if (count == 0)
        return;

    // Waiting on the pool from one of its own tasks could leave no worker for the new tasks, so nested work runs
    // here, as worker 0 of its own call.
    if (PoolTask::isActive()) {
        for (auto const index : std::views::iota(0uz, count))
            task(0, index);

        return;
    }

    // Workers take the next index as they finish, so a few slow tasks cannot hold up a whole static chunk.
    auto& context = ExecutionContext::getInstance();
    std::atomic<std::size_t> next{0};
    auto work = stdexec::starts_on(context.scheduler(), stdexec::just())
        | stdexec::bulk(stdexec::par, parallelWorkerCount(count), [&](std::size_t worker) {
                    PoolTask const inPool;
                    for (auto index = next.fetch_add(1, std::memory_order_relaxed); index < count;
                         index = next.fetch_add(1, std::memory_order_relaxed))
                        task(worker, index);
                });
    stdexec::sync_wait(work);
}

void
parallelFor(std::size_t count, std::function<void(std::size_t)> const& task)
{
    parallelForWorkers(count, [&](std::size_t /*worker*/, std::size_t index) { task(index); });
}

bool
isTrueForAll(std::size_t count, std::function<bool(std::size_t)> const& test)
{
    std::atomic_bool isHolding{true};
    parallelFor(count, [&](std::size_t index) {
        if (isHolding.load(std::memory_order_relaxed) && !test(index))
            isHolding.store(false, std::memory_order_relaxed);
    });

    return isHolding;
}

}  // namespace vibe::core
