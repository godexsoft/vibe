#pragma once

#include <string>
#include <vector>

namespace vibe::core {

/**
 * @brief Collects the warnings that the calling thread gives through `warn` while this object exists.
 *
 * Recorders on one thread nest; the innermost one collects. The warnings are logged as well.
 */
class WarningRecorder {
public:
    /**
     * @brief Starts collecting.
     *
     * @param warnings Receives the warnings; it must outlive this object
     */
    explicit WarningRecorder(std::vector<std::string>& warnings);

    /**
     * @brief Stops collecting.
     */
    ~WarningRecorder();

    /**
     * @brief Deleted copy constructor.
     */
    WarningRecorder(WarningRecorder const&) = delete;

    /**
     * @brief Deleted copy assignment operator.
     */
    WarningRecorder&
    operator=(WarningRecorder const&) = delete;

    /**
     * @brief Deleted move constructor.
     */
    WarningRecorder(WarningRecorder&&) = delete;

    /**
     * @brief Deleted move assignment operator.
     */
    WarningRecorder&
    operator=(WarningRecorder&&) = delete;

private:
    std::vector<std::string>* previous_;
};

/**
 * @brief Logs a warning about a scanned file, and hands it to the thread's `WarningRecorder`, if any.
 *
 * A saved scan repeats only the warnings given here, so code that scans files must not log them directly.
 *
 * @param message The warning
 */
void
warn(std::string const& message);

}  // namespace vibe::core
