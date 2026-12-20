#pragma once

#include "util/output.hpp"

#include <expected>
#include <memory>
#include <string>
#include <string_view>

namespace vibe::output::detail {

/**
 * @brief Owns terminal status, messages, and an optional log file for the output module.
 */
class Controller {
public:
    static Controller&
    getInstance();

    Controller(Controller const&) = delete;
    Controller(Controller&&) = delete;
    Controller&
    operator=(Controller const&) = delete;
    Controller&
    operator=(Controller&&) = delete;

    ~Controller();

    std::expected<void, OutputError>
    setLogFile(std::string const& path);

    void
    status(StatusSection section, StatusText text);

    void
    message(MessageLevel level, MessageText text);

    void
    print(std::string_view text);

    void
    suspend();

    void
    resume();

    void
    finish();

private:
    Controller();
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace vibe::output::detail
