#pragma once

#include <gtest/gtest.h>
#include <unistd.h>

#include <array>
#include <cstddef>
#include <format>
#include <stdexcept>
#include <string>
#include <string_view>

namespace vibe::testing {

/**
 * @brief The two ends of a pipe, closed when the test ends.
 */
class Pipe {
public:
    Pipe()
    {
        if (::pipe(ends_.data()) != 0)
            throw std::runtime_error("cannot open a pipe");
    }

    ~Pipe()
    {
        closeInput();
        ::close(ends_[0]);
    }

    Pipe(Pipe const&) = delete;
    Pipe(Pipe&&) = delete;
    Pipe&
    operator=(Pipe const&) = delete;
    Pipe&
    operator=(Pipe&&) = delete;

    [[nodiscard]] int
    output() const
    {
        return ends_[0];
    }

    void
    write(std::string_view text) const
    {
        ASSERT_EQ(static_cast<std::size_t>(::write(ends_[1], text.data(), text.size())), text.size());
    }

    void
    closeInput()
    {
        if (isOpen_)
            ::close(ends_[1]);

        isOpen_ = false;
    }

private:
    std::array<int, 2> ends_{};
    bool isOpen_{true};
};

/**
 * @brief A message as an editor sends it.
 */
inline std::string
framed(std::string_view text)
{
    return std::format("Content-Length: {}\r\n\r\n{}", text.size(), text);
}

}  // namespace vibe::testing
