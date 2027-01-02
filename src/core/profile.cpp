#include "core/profile.hpp"

#include "core/detail/profile_types.hpp"

#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <mutex>
#include <print>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vibe::core::profile {
namespace {

using detail::Registry;
using detail::Stage;

Registry&
registry()
{
    static Registry instance;
    return instance;
}

}  // namespace

bool
isEnabled()
{
    static constexpr auto kProfileEnvironmentVariable = "VIBE_PROFILE";

    static bool const kEnabled = std::getenv(kProfileEnvironmentVariable) != nullptr;

    return kEnabled;
}

void
add(std::string_view stage, double seconds)
{
    auto& reg = registry();
    std::scoped_lock const lock(reg.mutex);
    for (auto& entry : reg.stages) {
        if (entry.name == stage) {
            entry.seconds += seconds;
            ++entry.calls;
            return;
        }
    }

    reg.stages.push_back({.name = std::string(stage), .seconds = seconds, .calls = 1});
}

void
report(std::string_view title)
{
    static constexpr auto kProfile = "Profile: {}";
    static constexpr auto kProfileFormat = "Profile:   {:<28} {:>8.3f}s  {:>7} calls";

    if (!isEnabled())
        return;

    auto& reg = registry();
    std::vector<Stage> stages;
    {
        std::scoped_lock const lock(reg.mutex);
        stages = std::exchange(reg.stages, {});
    }

    if (stages.empty())
        return;

    std::println(stderr, kProfile, title);
    for (auto const& stage : stages)
        std::println(stderr, kProfileFormat, stage.name, stage.seconds, stage.calls);
}

Timer::Timer(std::string_view stage)
    : stage_(stage)
    , enabled_(isEnabled())
{
    if (enabled_)
        start_ = std::chrono::steady_clock::now();
}

Timer::~Timer()
{
    if (enabled_)
        add(stage_, std::chrono::duration<double>(std::chrono::steady_clock::now() - start_).count());
}

}  // namespace vibe::core::profile
