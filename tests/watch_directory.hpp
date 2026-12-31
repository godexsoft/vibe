#pragma once

#include "core/types.hpp"
#include "live/file_watch.hpp"
#include "util/pattern_string.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <utility>

namespace vibe::testing {

/**
 * @brief Watches the C++ files of a directory.
 */
inline live::FileWatch
watchCpp(std::filesystem::path const& directory)
{
    auto watch = live::FileWatch::start({DirectoryPath{directory}}, {util::PatternString{R"(.*\.(hpp|cpp)$)"}});
    EXPECT_TRUE(watch.has_value()) << watch.error();

    return std::move(watch).value();
}

}  // namespace vibe::testing
