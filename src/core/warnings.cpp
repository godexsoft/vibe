#include "core/warnings.hpp"

#include <spdlog/spdlog.h>

#include <string>
#include <utility>
#include <vector>

namespace vibe::core {
namespace {

constexpr auto kTextFormat = "{}";

std::vector<std::string>*&
recorded()
{
    thread_local std::vector<std::string>* warnings{};
    return warnings;
}

}  // namespace

WarningRecorder::WarningRecorder(std::vector<std::string>& warnings)
    : previous_(std::exchange(recorded(), &warnings))
{
}

WarningRecorder::~WarningRecorder()
{
    recorded() = previous_;
}

void
warn(std::string const& message)
{
    spdlog::warn(kTextFormat, message);
    if (auto* const warnings = recorded(); warnings != nullptr)
        warnings->push_back(message);
}

}  // namespace vibe::core
