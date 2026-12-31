#include "core/execution.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <cstddef>
#include <stdexcept>
#include <vector>

namespace vibe::testing {
namespace {

TEST(ExecutionTest, DefaultsToMostOfTheHardwareThreads)
{
    EXPECT_EQ(core::threadCountFor(0), 1);
    EXPECT_EQ(core::threadCountFor(1), 1);
    EXPECT_EQ(core::threadCountFor(2), 1);
    EXPECT_EQ(core::threadCountFor(5), 4);
    EXPECT_EQ(core::threadCountFor(10), 8);
    EXPECT_EQ(core::threadCountFor(16), 12);
    EXPECT_GE(core::defaultThreadCount(), 1);
}

TEST(ExecutionTest, ParallelForRunsEveryIndexOnce)
{
    std::vector<int> runs(1000);
    core::parallelFor(runs.size(), [&](std::size_t index) { ++runs[index]; });

    for (auto const& count : runs)
        EXPECT_EQ(count, 1);

    core::parallelFor(0, [](std::size_t) { FAIL() << "no task should run"; });
}

TEST(ExecutionTest, ParallelForWorkersRunsEachWorkerOneTaskAtATime)
{
    constexpr auto kTasks = 2000uz;
    auto const workers = core::parallelWorkerCount(kTasks);
    ASSERT_GE(workers, 1u);
    std::vector<int> runs(kTasks);
    std::vector<std::atomic<int>> busy(workers);
    std::atomic<bool> overlapped{false};
    std::atomic<bool> outOfRange{false};
    core::parallelForWorkers(kTasks, [&](std::size_t worker, std::size_t index) {
        if (worker >= workers) {
            outOfRange = true;
            return;
        }

        if (busy[worker].fetch_add(1) != 0)
            overlapped = true;

        ++runs[index];
        busy[worker].fetch_sub(1);
    });

    EXPECT_FALSE(outOfRange);
    EXPECT_FALSE(overlapped);
    for (auto const& count : runs)
        EXPECT_EQ(count, 1);
}

TEST(ExecutionTest, NestedParallelForRunsOnTheCallingWorker)
{
    constexpr auto kOuter = 64uz;
    constexpr auto kInner = 8uz;
    std::vector<int> runs(kOuter * kInner);
    core::parallelFor(kOuter, [&](std::size_t outer) {
        core::parallelForWorkers(kInner, [&](std::size_t worker, std::size_t inner) {
            EXPECT_EQ(worker, 0u);
            ++runs[(outer * kInner) + inner];
        });
    });

    for (auto const& count : runs)
        EXPECT_EQ(count, 1);
}

TEST(ExecutionTest, ParallelForRethrowsATaskFailure)
{
    EXPECT_THROW(
        core::parallelFor(
            8,
            [](std::size_t index) {
                if (index == 3)
                    throw std::runtime_error("task failed");
            }
        ),
        std::runtime_error
    );
}

TEST(ExecutionTest, IsTrueForAllTellsWhetherEveryTestHolds)
{
    static constexpr auto kCount = 1000uz;

    EXPECT_TRUE(core::isTrueForAll(0, [](std::size_t) { return false; }));
    EXPECT_TRUE(core::isTrueForAll(kCount, [](std::size_t index) { return index < kCount; }));
    for (auto const failing : {0uz, kCount / 2, kCount - 1})
        EXPECT_FALSE(core::isTrueForAll(kCount, [&](std::size_t index) { return index != failing; })) << failing;
}

TEST(ExecutionTest, RejectsASizeOfZeroOrAfterThePoolStarted)
{
    EXPECT_FALSE(core::ExecutionContext::configure(0));

    EXPECT_GE(core::ExecutionContext::getInstance().threadCount(), 1u);
    auto const late = core::ExecutionContext::configure(2);
    ASSERT_FALSE(late);
    EXPECT_NE(late.error().value_of().find("already running"), std::string::npos);
}

}  // namespace
}  // namespace vibe::testing
