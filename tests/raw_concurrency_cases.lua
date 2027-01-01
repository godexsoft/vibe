-- Exercise raw concurrency findings: headers, std and exec names, POSIX and C11 threads, and what stays allowed.
local checker = dofile(".spells/lib/raw_concurrency.lua")
local function findings(source) return checker.check(source, vibe.cpp.parse(source):value():rootNode()) end

local function describe(found)
    local lines = {}
    for _, finding in ipairs(found) do
        lines[#lines + 1] = ("%d:%d %s"):format(finding.line, finding.column, finding.message)
    end
    return table.concat(lines, "\n")
end

local function expect(source, expected)
    local found = findings(source)
    assert(#found == #expected, ("expected %d findings, got %d:\n%s"):format(#expected, #found, describe(found)))
    for index, prefix in ipairs(expected) do
        local finding = found[index]
        assert(finding.rule == "raw-concurrency", finding.rule)
        assert(
            finding.message:sub(1, #prefix) == prefix,
            ("finding %d: expected '%s', got:\n%s"):format(index, prefix, describe(found))
        )
    end
end

expect(
    [[
#include <thread>
#include <future>
#include <pthread.h>
#include "threads.h"
#include <mutex>
#include <stdexec/execution.hpp>
]],
    { "<thread>", "<future>", "<pthread.h>", "<threads.h>" }
)

expect(
    [[
void f() {
    std::thread worker([] {});
    std::jthread joined{[] {}};
    auto result = std::async(std::launch::async, [] { return 1; });
    std::future<int> pending;
    std::shared_future<int> shared;
    std::promise<void> done;
    ::std::packaged_task<int()> task;
    auto count = std::thread::hardware_concurrency();
    std::this_thread::sleep_for(kDelay);
}
using std::thread;
]],
    {
        "std::thread",
        "std::jthread",
        "std::async",
        "std::launch",
        "std::future",
        "std::shared_future",
        "std::promise",
        "std::packaged_task",
        "std::thread",
        "std::this_thread",
        "std::thread",
    }
)

local located = findings("void f() {\n    auto count = std::thread::hardware_concurrency();\n}\n")
assert(#located == 1 and located[1].line == 2 and located[1].column == 18, describe(located))

expect(
    [[
void f() {
    pthread_t handle;
    pthread_create(&handle, nullptr, run, nullptr);
    thrd_t other;
}
]],
    { "pthread_t", "pthread_create", "thrd_t" }
)

expect(
    [[
exec::static_thread_pool pool{4};
exec::single_thread_context single;
exec::timed_thread_context timer;
]],
    { "exec::static_thread_pool", "exec::single_thread_context", "exec::timed_thread_context" }
)

-- Synchronization, stdexec algorithms, names that only resemble threading, comments, and strings stay allowed.
expect(
    [[
#include <mutex>
// std::thread and pthread_create belong in the execution context.
void f(vibe::core::ExecutionContext& context) {
    std::mutex mutex;
    std::lock_guard lock{mutex};
    std::atomic<int> counter;
    auto work = stdexec::starts_on(context.scheduler(), stdexec::just()) | stdexec::then([] {});
    stdexec::sync_wait(std::move(work));
    my::thread local;
    auto name = "std::thread";
    int thread = 0;
    options.pthread_mode = 1;
    std::threads_view view;
}
]],
    {}
)
return true
