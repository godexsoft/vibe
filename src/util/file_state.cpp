#include "util/file_state.hpp"

#include <sys/stat.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>

namespace vibe::util {
namespace {

std::int64_t
nanoseconds(auto const& time)
{
    return std::chrono::nanoseconds(std::chrono::seconds(time.tv_sec) + std::chrono::nanoseconds(time.tv_nsec)).count();
}

}  // namespace

std::optional<FileState>
fileState(std::filesystem::path const& path)
{
    struct stat status{};
    if (::stat(path.c_str(), &status) != 0 || !S_ISREG(status.st_mode))
        return std::nullopt;

#ifdef __APPLE__
    auto const& modified = status.st_mtimespec;
    auto const& changed = status.st_ctimespec;
#else
    auto const& modified = status.st_mtim;
    auto const& changed = status.st_ctim;
#endif

    return FileState{
        .size = static_cast<std::uint64_t>(status.st_size),
        .modifiedNanoseconds = nanoseconds(modified),
        .changedNanoseconds = nanoseconds(changed),
        .inode = static_cast<std::uint64_t>(status.st_ino),
    };
}

bool
isRecent(FileState const& state, std::chrono::system_clock::time_point moment)
{
    using namespace std::chrono_literals;

    // Linux advances file times every few milliseconds. Whole seconds hint at a file system that stores no fraction.
    static constexpr auto kStep = std::chrono::nanoseconds(100ms);
    static constexpr auto kCoarseStep = std::chrono::nanoseconds(2s);

    auto const changed = std::chrono::nanoseconds(state.changedNanoseconds);
    auto const step = changed % 1s == 0ns ? kCoarseStep : kStep;
    auto const age = std::chrono::duration_cast<std::chrono::nanoseconds>(moment.time_since_epoch()) - changed;

    return std::chrono::abs(age) < step;
}

}  // namespace vibe::util
