#pragma once

#include <utility>

namespace vibe::testing {

/**
 * @brief Runs a test cleanup callback when the current scope exits.
 */
template <class Callback>
class OnScopeExit {
public:
    explicit OnScopeExit(Callback callback)
        : callback_(std::move(callback))
    {
    }

    ~OnScopeExit() noexcept
    {
        callback_();
    }

    OnScopeExit(OnScopeExit const&) = delete;
    OnScopeExit&
    operator=(OnScopeExit const&) = delete;
    OnScopeExit(OnScopeExit&&) = delete;
    OnScopeExit&
    operator=(OnScopeExit&&) = delete;

private:
    Callback callback_;
};

}  // namespace vibe::testing
