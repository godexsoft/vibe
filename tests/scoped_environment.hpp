#pragma once

#include <cstdlib>
#include <optional>
#include <string>
#include <utility>

namespace vibe::testing {

/**
 * @brief Sets or removes an environment variable, and restores it when the test ends.
 */
class ScopedEnvironment {
public:
    explicit ScopedEnvironment(std::string name, std::optional<std::string> const& value)
        : name_(std::move(name))
    {
        if (auto const* const previous = std::getenv(name_.c_str()); previous != nullptr)
            previous_ = previous;

        assign(value);
    }

    ~ScopedEnvironment() noexcept
    {
        assign(previous_);
    }

    ScopedEnvironment(ScopedEnvironment const&) = delete;
    ScopedEnvironment&
    operator=(ScopedEnvironment const&) = delete;
    ScopedEnvironment(ScopedEnvironment&&) = delete;
    ScopedEnvironment&
    operator=(ScopedEnvironment&&) = delete;

private:
    void
    assign(std::optional<std::string> const& value) const noexcept
    {
        if (value.has_value()) {
            setenv(name_.c_str(), value->c_str(), 1);
        } else {
            unsetenv(name_.c_str());
        }
    }

    std::string name_;
    std::optional<std::string> previous_;
};

}  // namespace vibe::testing
