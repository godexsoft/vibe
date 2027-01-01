#include "live/input_reader.hpp"

#include <sys/poll.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <limits>
#include <optional>
#include <string>

namespace vibe::live {
namespace {

constexpr auto kReadSize = 65536uz;

int
pollTimeout(std::optional<std::chrono::milliseconds> timeout)
{
    static constexpr auto kForever = -1;
    static constexpr auto kLongest = std::chrono::milliseconds(std::numeric_limits<int>::max());

    return timeout
        .transform([](std::chrono::milliseconds duration) {
            return static_cast<int>(std::clamp(duration, std::chrono::milliseconds(0), kLongest).count());
        })
        .value_or(kForever);
}

}  // namespace

InputReader::InputReader(int descriptor)
    : descriptor_(descriptor)
{
}

std::optional<std::string>
InputReader::read(std::optional<std::chrono::milliseconds> timeout)
{
    pollfd request{.fd = descriptor_, .events = POLLIN, .revents = 0};
    if (isClosed_ || ::poll(&request, 1, pollTimeout(timeout)) <= 0)
        return std::nullopt;

    auto count = 0z;
    std::string text;
    text.resize_and_overwrite(kReadSize, [&](char* buffer, std::size_t size) {
        count = ::read(descriptor_, buffer, size);
        return std::max(count, 0z);
    });
    if (count > 0)
        return text;

    isClosed_ = count == 0 || (errno != EINTR && errno != EAGAIN);

    return std::nullopt;
}

bool
InputReader::isClosed() const
{
    return isClosed_;
}

}  // namespace vibe::live
