#include "live/input_reader.hpp"
#include "pipe.hpp"

#include <gtest/gtest.h>

#include <optional>
#include <string>

namespace {

using namespace std::chrono_literals;
using vibe::live::InputReader;
using vibe::testing::Pipe;

TEST(InputReaderTest, ReadsWhatIsThereUntilTheEnd)
{
    Pipe pipe;
    InputReader reader(pipe.output());
    EXPECT_EQ(reader.read(0ms), std::nullopt);
    EXPECT_FALSE(reader.isClosed());

    pipe.write("one");
    pipe.write(std::string("\0two", 4));
    EXPECT_EQ(reader.read(std::nullopt), std::string("one\0two", 7));
    EXPECT_EQ(reader.read(0ms), std::nullopt);

    pipe.write("last");
    pipe.closeInput();
    EXPECT_EQ(reader.read(std::nullopt), "last");
    EXPECT_FALSE(reader.isClosed());
    EXPECT_EQ(reader.read(std::nullopt), std::nullopt);
    EXPECT_TRUE(reader.isClosed());
    EXPECT_EQ(reader.read(std::nullopt), std::nullopt);
}

}  // namespace
