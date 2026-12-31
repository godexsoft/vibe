#include "relic/detail/cache_directory.hpp"

#include "relic/detail/checksum.hpp"

#include <cstdlib>
#include <expected>
#include <filesystem>
#include <format>
#include <string>

namespace vibe::relic::detail {
namespace {

constexpr auto kVibe = "vibe";
constexpr auto kRelics = "relics";
constexpr auto kOverride = "VIBE_RELIC_DIR";
constexpr auto kNoCacheDirectory = "No user cache directory is available; set VIBE_RELIC_DIR.";
constexpr auto kDisabled = "Relics are turned off: VIBE_RELIC_DIR is set but empty.";
#ifdef __APPLE__
constexpr auto kLibrary = "Library";
constexpr auto kCaches = "Caches";
#else
constexpr auto kDotCache = ".cache";
#endif

std::filesystem::path
userCacheDirectory()
{
    static constexpr auto kXdg = "XDG_CACHE_HOME";
    static constexpr auto kHome = "HOME";

    if (auto const* xdg = std::getenv(kXdg); xdg != nullptr && *xdg != '\0') {
        auto const path = std::filesystem::path(xdg);
        if (path.is_absolute())
            return path / kVibe / kRelics;
    }

    if (auto const* home = std::getenv(kHome); home != nullptr && *home != '\0') {
#ifdef __APPLE__
        return std::filesystem::path(home) / kLibrary / kCaches / kVibe / kRelics;
#else
        return std::filesystem::path(home) / kDotCache / kVibe / kRelics;
#endif
    }

    return {};
}

}  // namespace

std::expected<std::filesystem::path, std::string>
cacheDirectory(std::filesystem::path const& root)
{
    auto const* const chosen = std::getenv(kOverride);
    if (chosen != nullptr && *chosen == '\0')
        return std::unexpected(kDisabled);

    auto const base = chosen != nullptr ? std::filesystem::absolute(chosen) : userCacheDirectory();
    if (base.empty())
        return std::unexpected(kNoCacheDirectory);

    return base / std::format("{:016x}", checksum(root.generic_string()));
}

}  // namespace vibe::relic::detail
