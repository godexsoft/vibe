#include "core/execution.hpp"
#include "core/types.hpp"
#include "core/warnings.hpp"
#include "parse/source_processing.hpp"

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

TEST(WarningRecorderTest, CollectsWhatTheScannerCannotRead)
{
    std::vector<std::string> warnings;
    vibe::core::WarningRecorder const recorder(warnings);
    ASSERT_TRUE(vibe::parse::extractContext(vibe::SourceText{"///\nint one();\n"}, "one.hpp").has_value());
    ASSERT_EQ(warnings.size(), 1);
    EXPECT_TRUE(warnings.front().contains("one.hpp:1:1: parser found no document")) << warnings.front();
}

}  // namespace
