#include "relic/scan_key.hpp"

#include "util/executable.hpp"
#include "util/file_state.hpp"

#include <format>
#include <optional>
#include <string>

namespace vibe::relic {
namespace {

std::optional<std::string>
readBuildIdentity()
{
    auto const executable = util::executablePath();
    if (!executable.has_value())
        return std::nullopt;

    return util::fileState(*executable).transform([&](util::FileState const& state) {
        return std::format(
            "{} {} {} {} {}",
            VIBE_VERSION,
            executable->string(),
            state.size,
            state.modifiedNanoseconds,
            state.changedNanoseconds
        );
    });
}

}  // namespace

std::optional<std::string>
buildIdentity()
{
    // A build can replace the executable while this process runs, which would then claim relics of the new code.
    static auto const kIdentity = readBuildIdentity();

    return kIdentity;
}

}  // namespace vibe::relic
