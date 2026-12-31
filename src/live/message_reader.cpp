#include "live/message_reader.hpp"

#include <sys/poll.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <expected>
#include <limits>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <system_error>

namespace vibe::live {
namespace {

constexpr auto kLineEnd = std::string_view("\r\n");
constexpr auto kHeaderEnd = std::string_view("\r\n\r\n");
constexpr auto kLengthName = std::string_view("content-length:");
constexpr auto kMaxHeaderSize = 4096uz;
constexpr auto kReadSize = 65536uz;
constexpr auto kNotAMessageError = "The input is not a message with a Content-Length header";

int
pollTimeout(std::optional<std::chrono::milliseconds> timeout)
{
    static constexpr auto kForever = -1;
    if (!timeout.has_value())
        return kForever;

    return static_cast<int>(
        std::clamp<std::chrono::milliseconds::rep>(timeout->count(), 0, std::numeric_limits<int>::max())
    );
}

bool
isLengthHeader(std::string_view line)
{
    return std::ranges::equal(line.substr(0, kLengthName.size()), kLengthName, [](char lhs, char rhs) {
        return std::tolower(static_cast<unsigned char>(lhs)) == rhs;
    });
}

std::optional<std::size_t>
contentLength(std::string_view header)
{
    for (auto const part : header | std::views::split(kLineEnd)) {
        std::string_view const line(part);
        if (!isLengthHeader(line))
            continue;

        auto const value = line.substr(kLengthName.size());
        auto const digits = value.substr(std::min(value.find_first_not_of(' '), value.size()));
        auto length = 0uz;
        auto const parsed = std::from_chars(digits.data(), digits.data() + digits.size(), length);

        return parsed.ec == std::errc{} ? std::optional(length) : std::nullopt;
    }

    return std::nullopt;
}

}  // namespace

MessageReader::MessageReader(int descriptor)
    : descriptor_(descriptor)
{
}

std::expected<std::optional<std::string>, std::string>
MessageReader::take()
{
    if (!length_.has_value()) {
        auto const end = input_.find(kHeaderEnd);
        if (end == std::string::npos) {
            if (input_.size() > kMaxHeaderSize)
                return std::unexpected(kNotAMessageError);

            return std::nullopt;
        }

        length_ = contentLength(std::string_view(input_).substr(0, end));
        if (!length_.has_value())
            return std::unexpected(kNotAMessageError);

        input_.erase(0, end + kHeaderEnd.size());
    }

    if (input_.size() < *length_)
        return std::nullopt;

    auto message = input_.substr(0, *length_);
    input_.erase(0, *length_);
    length_.reset();

    return message;
}

void
MessageReader::read(std::optional<std::chrono::milliseconds> timeout)
{
    pollfd request{.fd = descriptor_, .events = POLLIN, .revents = 0};
    if (isClosed_ || ::poll(&request, 1, pollTimeout(timeout)) <= 0)
        return;

    std::array<char, kReadSize> buffer{};
    auto const count = ::read(descriptor_, buffer.data(), buffer.size());
    if (count > 0) {
        input_.append(buffer.data(), static_cast<std::size_t>(count));
    } else if (count == 0 || (errno != EINTR && errno != EAGAIN)) {
        isClosed_ = true;
    }
}

bool
MessageReader::isClosed() const
{
    return isClosed_;
}

void
wait(std::optional<std::chrono::milliseconds> timeout)
{
    ::poll(nullptr, 0, pollTimeout(timeout));
}

}  // namespace vibe::live
