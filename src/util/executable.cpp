#include "util/executable.hpp"

#include <filesystem>
#include <optional>
#include <system_error>

#ifdef __APPLE__
#include <mach-o/dyld.h>

#include <cstdint>
#include <string>
#endif

namespace vibe::util {

std::optional<std::filesystem::path>
executablePath()
{
    namespace fs = std::filesystem;
    std::error_code error;
#ifdef __APPLE__
    std::uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    std::string buffer(size, '\0');
    if (_NSGetExecutablePath(buffer.data(), &size) != 0)
        return std::nullopt;
    auto executable = fs::canonical(fs::path(buffer.c_str()), error);
#else
    constexpr auto kProcExecutable = "/proc/self/exe";
    auto executable = fs::read_symlink(kProcExecutable, error);
#endif
    if (error)
        return std::nullopt;

    return executable;
}

}  // namespace vibe::util
