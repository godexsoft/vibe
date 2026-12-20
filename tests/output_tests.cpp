#include "util/detail/output_controller.hpp"
#include "util/output.hpp"

#include <gtest/gtest.h>
#include <spdlog/common.h>
#include <spdlog/spdlog.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace vibe::testing {
namespace {

TEST(OutputTest, WritesStatusMessagesAndLogLevelsToTheLogFile)
{
    auto const path = std::filesystem::temp_directory_path() / "vibe_output_mutation_test.log";
    std::filesystem::remove(path);

    ASSERT_TRUE(output::setLogFile(path.string()).has_value());

    output::status(output::StatusSection{"Build"}, output::StatusText{"Starting"});
    output::status(output::StatusSection{"Section"}, output::StatusText{""});
    output::message(output::MessageLevel{"warn"}, output::MessageText{"direct warning"});
    output::detail::Controller::getInstance()
        .message(output::MessageLevel{"info"}, output::MessageText{"controller message"});
    output::suspend();
    output::message(output::MessageLevel{"info"}, output::MessageText{"while suspended"});
    output::resume();

    output::installLogger();
    spdlog::set_level(spdlog::level::debug);
    spdlog::warn("logged warning");
    spdlog::error("logged error");
    spdlog::critical("logged fatal");
    spdlog::debug("logged debug");
    output::finish();

    std::ifstream stream(path);
    ASSERT_TRUE(stream.good());

    std::string const contents(std::istreambuf_iterator<char>{stream}, {});
    EXPECT_EQ(
        contents,
        "Build: Starting\nSection\nwarn: direct warning\ninfo: controller message\ninfo: while suspended\n"
        "warn: logged warning\nerror: logged error\nfatal: logged fatal\ndebug: logged debug\n"
    );

    std::filesystem::remove(path);
}

}  // namespace
}  // namespace vibe::testing
