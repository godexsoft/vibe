#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace vibe::render {

/**
 * @brief How serious a finding is.
 */
enum class Severity : std::uint8_t {
    Error,    ///< Something that is certainly wrong.
    Warning,  ///< Something to look at, and the default.
    Note,     ///< Something worth knowing that needs no change.
};

/**
 * @brief The name of `Severity::Error`.
 */
inline constexpr std::string_view kErrorName = "error";

/**
 * @brief The name of `Severity::Warning`.
 */
inline constexpr std::string_view kWarningName = "warning";

/**
 * @brief The name of `Severity::Note`.
 */
inline constexpr std::string_view kNoteName = "note";

/**
 * @brief How spells and reports call each severity.
 */
inline constexpr auto kSeverityNames = std::to_array<std::pair<std::string_view, Severity>>({
    {kErrorName, Severity::Error},
    {kWarningName, Severity::Warning},
    {kNoteName, Severity::Note},
});

/**
 * @brief A place in a source file, counted from one.
 */
struct Position {
    /**
     * @brief The line.
     */
    std::size_t line{};

    /**
     * @brief The byte in the line, if known.
     */
    std::optional<std::size_t> column;

    /**
     * @brief Orders positions as they appear in a file, a whole line before the columns in it.
     */
    auto
    operator<=>(Position const&) const = default;
};

/**
 * @brief Something a spell found in a source file.
 */
struct Finding {
    /**
     * @brief The file, named as the spell named it.
     */
    std::string file;

    /**
     * @brief Where the finding starts.
     */
    Position start;

    /**
     * @brief The position after its last byte, if known.
     */
    std::optional<Position> end;

    /**
     * @brief The name of the rule that the source breaks.
     */
    std::string rule;

    /**
     * @brief The name of the check that the rule belongs to, if it is known. `NOLINT` takes this name.
     */
    std::optional<std::string> check;

    /**
     * @brief What is wrong, without the location and the rule.
     */
    std::string message;

    /**
     * @brief How serious it is.
     */
    Severity severity = Severity::Warning;

    /**
     * @brief The one-based ID of the fixit that resolves the finding, if there is one.
     */
    std::optional<std::size_t> fixit;
};

}  // namespace vibe::render
