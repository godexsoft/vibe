#include "core/execution.hpp"
#include "core/warnings.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <string>
#include <vector>

namespace {

TEST(WarningRecorderTest, CollectsOnlyItsOwnThreadAndScope)
{
    std::vector<std::string> outer;
    std::vector<std::string> inner;
    vibe::core::warn("before");
    {
        vibe::core::WarningRecorder const outerRecorder(outer);
        vibe::core::warn("one");
        {
            vibe::core::WarningRecorder const innerRecorder(inner);
            vibe::core::warn("two {}");
        }
        vibe::core::parallelFor(4, [](std::size_t /*index*/) { vibe::core::warn("elsewhere"); });
        vibe::core::warn("three");
    }
    vibe::core::warn("after");
    EXPECT_EQ(outer, (std::vector<std::string>{"one", "three"}));
    EXPECT_EQ(inner, std::vector<std::string>{"two {}"});
}

}  // namespace
