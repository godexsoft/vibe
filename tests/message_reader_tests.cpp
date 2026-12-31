#include "live/message_reader.hpp"
#include "pipe.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <format>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace std::chrono_literals;
using vibe::live::MessageReader;
using vibe::testing::framed;
using vibe::testing::Pipe;

TEST(MessageReaderTest, TakesMessagesFromAnyPiecesOfInput)
{
    // A length counts bytes, and other headers and spellings are allowed.
    auto const input = std::format(
        "{}content-type: x\r\nCONTENT-LENGTH:5\r\n\r\nz\u00e4\r\n{}{}",
        framed("{\"one\":1}"),
        framed(""),
        framed(std::string(100'000, 'x'))
    );
    for (auto const size : {1uz, 7uz, 4096uz, 60'000uz}) {
        Pipe pipe;
        MessageReader reader(pipe.output());
        std::vector<std::string> messages;
        for (auto const offset : std::views::iota(0uz, (input.size() + size - 1) / size)) {
            pipe.write(std::string_view(input).substr(offset * size, size));
            reader.read(0ms);
            while (true) {
                auto const message = reader.take();
                ASSERT_TRUE(message.has_value()) << message.error();
                if (!message->has_value())
                    break;

                messages.push_back(**message);
            }
        }

        EXPECT_EQ(messages, (std::vector<std::string>{"{\"one\":1}", "z\u00e4\r\n", "", std::string(100'000, 'x')}));
        EXPECT_FALSE(reader.isClosed());
        pipe.closeInput();
        reader.read(std::nullopt);
        EXPECT_TRUE(reader.isClosed());
    }
}

TEST(MessageReaderTest, RejectsOtherInput)
{
    for (auto const& input : {
             std::string("Content-Type: x\r\n\r\n"),
             std::string("Content-Length: many\r\n\r\n"),
             std::string("Content-Length:\r\n\r\n"),
             std::string("Content-Length: -4\r\n\r\n"),
             std::string("Content-Length: 99999999999999999999999\r\n\r\n"),
             std::string(5000, 'x'),
         }) {
        SCOPED_TRACE(input.substr(0, 60));
        Pipe const pipe;
        MessageReader reader(pipe.output());
        pipe.write(input);
        reader.read(0ms);
        EXPECT_FALSE(reader.take().has_value());
    }
}

}  // namespace
