#include "live/event_source.hpp"
#include "live/input_reader.hpp"
#include "pipe.hpp"
#include "temp_directory.hpp"
#include "watch_directory.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <optional>
#include <vector>

namespace {

namespace fs = std::filesystem;

using namespace std::chrono_literals;
using vibe::live::Event;
using vibe::live::EventSource;
using vibe::live::InputReader;
using vibe::testing::Pipe;
using vibe::testing::TempDirectory;
using vibe::testing::watchCpp;

TEST(EventSourceTest, ReturnsInputThenTheEnd)
{
    Pipe pipe;
    EventSource events(InputReader(pipe.output()), std::nullopt);
    EXPECT_EQ(events.next(0ms), std::nullopt);

    pipe.write("text");
    pipe.closeInput();
    EXPECT_EQ(events.next(0ms), (Event{.kind = Event::Kind::Input, .text = "text"}));
    EXPECT_EQ(events.next(std::nullopt), Event{.kind = Event::Kind::Closed});
    EXPECT_EQ(events.next(0ms), Event{.kind = Event::Kind::Closed});
}

TEST(EventSourceTest, WaitsNoLongerThanAsked)
{
    static constexpr auto kTimeout = 60ms;

    TempDirectory const directory("vibe_event_source_test");
    directory.createFile("file.hpp", "int a;\n");
    Pipe const pipe;
    EventSource both(InputReader(pipe.output()), watchCpp(directory.root()));
    EventSource files(std::nullopt, watchCpp(directory.root()));
    for (auto* const events : {&both, &files}) {
        auto const start = std::chrono::steady_clock::now();
        EXPECT_EQ(events->next(kTimeout), std::nullopt);
        EXPECT_GE(std::chrono::steady_clock::now() - start, kTimeout);
        EXPECT_LT(std::chrono::steady_clock::now() - start, 1s);
    }
}

TEST(EventSourceTest, ReportsChangedFilesWhileItWaits)
{
    TempDirectory const directory("vibe_event_source_test");
    auto const file = directory.createFile("file.hpp", "int a;\n");
    Pipe const pipe;
    EventSource events(InputReader(pipe.output()), watchCpp(directory.root()), 5ms);
    directory.createFile("file.hpp", "int edited;\n");
    auto const event = events.next(10s);
    ASSERT_TRUE(event.has_value());
    EXPECT_EQ(event->kind, Event::Kind::Changed);
    EXPECT_EQ(event->files, std::vector<fs::path>{file});
}

}  // namespace
