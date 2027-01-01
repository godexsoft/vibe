#include "relic/scan_key.hpp"

#include "util/checksum.hpp"
#include "util/executable.hpp"
#include "util/file_io.hpp"
#include "util/monadic_pipe.hpp"  // IWYU pragma: keep

#include <fn/and_then.hpp>

#include <filesystem>
#include <format>
#include <optional>
#include <string>
#include <string_view>

namespace vibe::relic {
namespace {

// How CMakeLists.txt starts the version of everything but a release.
constexpr auto kDevelopmentPrefix = std::string_view("dev-");

}  // namespace

std::optional<std::string>
buildIdentity(std::string_view version, std::optional<std::filesystem::path> const& executable)
{
    if (!version.starts_with(kDevelopmentPrefix))
        return std::string(version);

    return executable | fn::and_then([&](std::filesystem::path const& path) -> std::optional<std::string> {
               auto const content = util::readFileContents(path);
               if (!content.has_value())
                   return std::nullopt;

               return std::format("{} {:016x}", version, util::checksum(*content));
           });
}

std::optional<std::string>
buildIdentity()
{
    // A build can replace the executable while this process runs, which would then claim relics of the new code.
    static auto const kIdentity = buildIdentity(VIBE_VERSION, util::executablePath());

    return kIdentity;
}

}  // namespace vibe::relic
