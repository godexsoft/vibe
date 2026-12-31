#pragma once

#include "core/types.hpp"
#include "live/file_watch.hpp"
#include "util/file_state.hpp"
#include "util/pattern_string.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <utility>

namespace vibe::testing {

/**
 * @brief A moment long after every change a test makes, so that no file counts as just changed.
 */
inline std::chrono::system_clock::time_point
muchLater()
{
    return std::chrono::system_clock::now() + std::chrono::hours(1);
}

/**
 * @brief The moment at which a file changed.
 */
inline std::chrono::system_clock::time_point
changeOf(std::filesystem::path const& file)
{
    auto const state = util::fileState(file);
    EXPECT_TRUE(state.has_value());
    auto const time = std::chrono::nanoseconds(state.has_value() ? state->changedNanoseconds : 0);

    return std::chrono::system_clock::time_point(std::chrono::duration_cast<std::chrono::system_clock::duration>(time));
}

/**
 * @brief Watches the C++ files of a directory.
 */
inline live::FileWatch
watchCpp(std::filesystem::path const& directory, live::FileWatch::Now now = muchLater)
{
    auto watch =
        live::FileWatch::start({DirectoryPath{directory}}, {util::PatternString{R"(.*\.(hpp|cpp)$)"}}, std::move(now));
    EXPECT_TRUE(watch.has_value()) << watch.error();

    return std::move(watch).value();
}

}  // namespace vibe::testing
