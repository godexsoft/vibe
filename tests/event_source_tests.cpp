#include "live/event_source.hpp"
#include "live/message_reader.hpp"
#include "pipe.hpp"
#include "temp_directory.hpp"
#include "wait.hpp"
#include "watch_directory.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <format>
#include <optional>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;

using namespace std::chrono_literals;
using vibe::live::Event;
using vibe::live::EventSource;
using vibe::live::MessageReader;
using vibe::testing::framed;
using vibe::testing::Pipe;
using vibe::testing::TempDirectory;
using vibe::testing::watchCpp;

// Longer than the steps in which file systems advance their clocks.
void
letFilesSettle()
{
    vibe::testing::waitFor(150ms);
}

TEST(EventSourceTest, ReturnsMessagesThenTheEnd)
{
    Pipe pipe;
    EventSource events(MessageReader(pipe.output()), std::nullopt);
    EXPECT_EQ(events.next(0ms).value(), std::nullopt);

    pipe.write(std::format("{}{}Content-Length: 9\r\n\r\ncut", framed("first"), framed("second")));
    pipe.closeInput();
    for (auto const* const text : {"first", "second"}) {
        auto const event = events.next(0ms).value();
        ASSERT_TRUE(event.has_value());
        EXPECT_EQ(event->kind, Event::Kind::Message);
        EXPECT_EQ(event->text, text);
    }

    EXPECT_EQ(events.next(std::nullopt).value(), Event{.kind = Event::Kind::Closed});
    EXPECT_EQ(events.next(0ms).value(), Event{.kind = Event::Kind::Closed});
}

TEST(EventSourceTest, WaitsNoLongerThanAsked)
{
    static constexpr auto kTimeout = 60ms;

    TempDirectory const directory("vibe_event_source_test");
    directory.createFile("file.hpp", "int a;\n");
    Pipe const pipe;
    EventSource both(MessageReader(pipe.output()), watchCpp(directory.root()));
    EventSource files(std::nullopt, watchCpp(directory.root()));
    for (auto* const events : {&both, &files}) {
        auto const start = std::chrono::steady_clock::now();
        EXPECT_EQ(events->next(kTimeout).value(), std::nullopt);
        EXPECT_GE(std::chrono::steady_clock::now() - start, kTimeout);
        EXPECT_LT(std::chrono::steady_clock::now() - start, 1s);
    }
}

TEST(EventSourceTest, ReportsChangedFilesWhileItWaits)
{
    TempDirectory const directory("vibe_event_source_test");
    auto const file = directory.createFile("file.hpp", "int a;\n");
    letFilesSettle();
    Pipe const pipe;
    EventSource events(MessageReader(pipe.output()), watchCpp(directory.root()));
    directory.createFile("file.hpp", "int b;\n");
    auto const event = events.next(10s).value();
    ASSERT_TRUE(event.has_value());
    EXPECT_EQ(event->kind, Event::Kind::Changed);
    EXPECT_EQ(event->files, std::vector<fs::path>{file});
}

TEST(EventSourceTest, ReportsBrokenInput)
{
    Pipe const pipe;
    EventSource events(MessageReader(pipe.output()), std::nullopt);
    pipe.write("hello\r\n\r\n");
    EXPECT_FALSE(events.next(0ms).has_value());
}

}  // namespace
