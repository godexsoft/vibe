#pragma once

#include <cstddef>
#include <mutex>
#include <string>
#include <vector>

namespace vibe::core::profile::detail {

/**
 * @brief A profiled stage, with its total time and the number of timed calls.
 */
struct Stage {
    std::string name;
    double seconds{};
    std::size_t calls{};
};

/**
 * @brief The stages recorded so far, guarded for recording from worker threads.
 */
struct Registry {
    std::mutex mutex;
    std::vector<Stage> stages;  // in first-use order, so reports follow the pipeline
};

}  // namespace vibe::core::profile::detail
