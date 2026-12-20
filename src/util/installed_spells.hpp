#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <system_error>

#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

namespace vibe::util {

/**
 * @brief Finds the spell directory installed beside the running executable.
 * @return The directory, or empty for a development build
 */
inline std::optional<std::filesystem::path>
installedSpellDirectory()
{
    namespace fs = std::filesystem;
    std::error_code error;
#ifdef __APPLE__
    std::uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    std::string buffer(size, '\0');
    if (_NSGetExecutablePath(buffer.data(), &size) != 0)
        return std::nullopt;
    auto const executable = fs::canonical(fs::path(buffer.c_str()), error);
#else
    constexpr auto kProcExecutable = "/proc/self/exe";
    auto const executable = fs::read_symlink(kProcExecutable, error);
#endif
    if (error)
        return std::nullopt;

    constexpr auto kInstalledSpells = "share/vibe/spells";
    auto spells = executable.parent_path().parent_path() / kInstalledSpells;
    if (fs::is_directory(spells, error))
        return spells;

    return std::nullopt;
}

}  // namespace vibe::util
