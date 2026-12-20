#include "util/detail/output_controller.hpp"

#include "core/execution.hpp"
#include "util/detail/message_format.hpp"
#include "util/output.hpp"

#ifdef __linux__
#include <asm-generic/ioctls.h>
#endif
#include <sys/ioctl.h>
#ifdef __APPLE__
#include <sys/ttycom.h>
#endif
#include <exec/repeat_until.hpp>
#include <exec/timed_scheduler.hpp>
#include <stdexec/execution.hpp>
#include <unistd.h>

#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <expected>
#include <format>
#include <memory>
#include <mutex>
#include <print>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vibe::output {
namespace {

using detail::Decoration;

constexpr auto kFrameIntervalMilliseconds = 160;
constexpr auto kFrameInterval = std::chrono::milliseconds(kFrameIntervalMilliseconds);

/**
 * @brief Whether stderr is an interactive terminal that can show the animated status line.
 */
bool
isInteractiveTerminal()
{
    static constexpr auto kTerminalEnvironmentVariable = "TERM";
    static constexpr auto kDumb = "dumb";

    auto const* term = std::getenv(kTerminalEnvironmentVariable);

    return isatty(STDERR_FILENO) != 0 && term != nullptr && std::string_view(term) != kDumb;
}

/**
 * @brief Whether the user asked for output without colors; see https://no-color.org.
 */
bool
isColorDisabled()
{
    static constexpr auto kNoColorEnvironmentVariable = "NO_COLOR";

    auto const* noColor = std::getenv(kNoColorEnvironmentVariable);

    return noColor != nullptr && *noColor != '\0';
}

}  // namespace

namespace detail {

struct Controller::Impl {
    ~Impl()
    {
        // Cancel the pending frame wait and let the animation finish before tearing down.
        animation_.request_stop();
        stdexec::sync_wait(animation_.join());

        finish();
        if (file_ != nullptr)
            std::fclose(file_);
    }

    std::expected<void, OutputError>
    setLogFile(std::string const& path)
    {
        static constexpr auto kA = "a";

        auto* file = std::fopen(path.c_str(), kA);
        if (file == nullptr)
            return std::unexpected(OutputError{std::format("Cannot open log file: {}", path)});

        std::scoped_lock const lock(mutex_);
        clear();
        if (file_ != nullptr)
            std::fclose(file_);

        file_ = file;

        return {};
    }

    void
    status(std::string_view section, std::string_view text)
    {
        static constexpr auto kColonSpace = ": ";

        std::scoped_lock const lock(mutex_);
        auto line = std::string(section);
        if (!line.empty() && !text.empty())
            line += kColonSpace;

        line += text;
        if (terminal_ && file_ == nullptr) {
            section_ = section;
            detail_ = text;
            active_ = true;
            frame_ = 0;
            draw();
        } else {
            writeLine(line);
        }
    }

    void
    message(std::string_view level, std::string_view text)
    {
        std::scoped_lock const lock(mutex_);
        clear();
        writeLine(detail::formatMessage(level, text, file_ == nullptr ? decoration_ : Decoration::Plain));
        if (active_ && file_ == nullptr)
            draw();
    }

    void
    print(std::string_view text)
    {
        std::scoped_lock const lock(mutex_);
        clear();
        emit(stdout, std::string(text));
        if (active_ && file_ == nullptr)
            draw();
    }

    void
    suspend()
    {
        std::scoped_lock const lock(mutex_);
        clear();
        suspended_ = true;
    }

    void
    resume()
    {
        std::scoped_lock const lock(mutex_);
        suspended_ = false;
        for (auto const& [stream, line] : held_)
            emit(stream, line);

        held_.clear();

        // The stage shown before the full-screen interface is over; the next status starts a new one.
        active_ = false;
        section_.clear();
        detail_.clear();
    }

    void
    finish()
    {
        std::scoped_lock const lock(mutex_);
        clear();
        active_ = false;
        section_.clear();
        detail_.clear();
    }

    Impl()
        : terminal_(isInteractiveTerminal())
        , decoration_(terminal_ && !isColorDisabled() ? Decoration::Terminal : Decoration::Plain)
    {
        if (terminal_) {
            // Getting the shared context here creates it first, so it outlives this controller and the
            // animation can be joined in the destructor. The timer only waits; drawing a frame is too
            // brief to queue behind pool work, which would freeze the spinner during long stages.
            auto& execution = core::ExecutionContext::getInstance();

            stdexec::spawn(
                exec::schedule_after(execution.timer(), kFrameInterval)  //
                    | stdexec::then([this] noexcept {
                          std::scoped_lock const lock(mutex_);
                          if (active_)
                              draw();

                          return false;
                      })  //
                    | exec::repeat_until(),
                animation_.get_token()
            );
        }
    }

    void
    clear() const
    {
        static constexpr auto kR0332K = "\r\033[2K";

        if (terminal_ && file_ == nullptr && active_ && !suspended_) {
            std::fputs(kR0332K, stderr);
            std::fflush(stderr);
        }
    }

    void
    draw()
    {
        static constexpr auto kClearStatusLineFormat = "\r\033[2K{}";

        if (suspended_)
            return;

        static constexpr std::array kFrames{"⠋", "⠙", "⠹", "⠸", "⠼", "⠴", "⠦", "⠧", "⠇", "⠏"};
        winsize size{};
        auto const columns = ioctl(STDERR_FILENO, TIOCGWINSZ, &size) == 0 ? std::size_t{size.ws_col} : 0uz;
        auto const line =
            detail::formatStatus(kFrames[frame_++ % kFrames.size()], section_, detail_, columns, decoration_);
        std::print(stderr, kClearStatusLineFormat, line);
        std::fflush(stderr);
    }

    void
    writeLine(std::string line)
    {
        emit(file_ == nullptr ? stderr : file_, std::move(line));
    }

    /**
     * @brief Writes a line, or holds it while suspended if it would reach the terminal.
     */
    void
    emit(std::FILE* stream, std::string line)
    {
        if (suspended_ && stream != file_) {
            held_.emplace_back(stream, std::move(line));
            return;
        }

        std::println(stream, "{}", line);
        std::fflush(stream);
    }

private:
    std::mutex mutex_;
    stdexec::counting_scope animation_;
    std::FILE* file_ = nullptr;
    std::string section_;
    std::string detail_;
    std::size_t frame_ = 0;
    bool terminal_;
    Decoration decoration_;
    bool active_ = false;
    bool suspended_ = false;
    std::vector<std::pair<std::FILE*, std::string>> held_;
};

Controller&
Controller::getInstance()
{
    static Controller instance;
    return instance;
}

Controller::Controller()
    : impl_(std::make_unique<Impl>())
{
}

Controller::~Controller() = default;

std::expected<void, OutputError>
Controller::setLogFile(std::string const& path)
{
    return impl_->setLogFile(path);
}

void
Controller::status(StatusSection section, StatusText text)
{
    impl_->status(section, text);
}

void
Controller::message(MessageLevel level, MessageText text)
{
    impl_->message(level, text);
}

void
Controller::print(std::string_view text)
{
    impl_->print(text);
}

void
Controller::suspend()
{
    impl_->suspend();
}

void
Controller::resume()
{
    impl_->resume();
}

void
Controller::finish()
{
    impl_->finish();
}

}  // namespace detail
}  // namespace vibe::output
