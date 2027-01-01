#include "core/warnings.hpp"

#include <spdlog/spdlog.h>

#include <string>
#include <utility>
#include <vector>

namespace vibe::core {
namespace {

constexpr auto kTextFormat = "{}";

// Where the warnings of this thread go, if anywhere.
constinit thread_local std::vector<std::string>* gRecorder = nullptr;

}  // namespace

WarningRecorder::WarningRecorder(std::vector<std::string>& warnings)
    : previous_(std::exchange(gRecorder, &warnings))
{
}

WarningRecorder::~WarningRecorder()
{
    gRecorder = previous_;
}

void
warn(std::string const& message)
{
    spdlog::warn(kTextFormat, message);
    if (gRecorder != nullptr)
        gRecorder->push_back(message);
}

}  // namespace vibe::core
