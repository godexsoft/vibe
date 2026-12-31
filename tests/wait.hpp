#pragma once

#include <sys/poll.h>

#include <chrono>

namespace vibe::testing {

/**
 * @brief Blocks the calling test for some time.
 */
inline void
waitFor(std::chrono::milliseconds time)
{
    ::poll(nullptr, 0, static_cast<int>(time.count()));
}

}  // namespace vibe::testing
