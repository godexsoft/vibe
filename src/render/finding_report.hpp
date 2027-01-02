#pragma once

#include "render/finding.hpp"
#include "render/fixit.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace vibe::render {

/**
 * @brief How `vibe cast` shows findings.
 */
enum class ReportFormat : std::uint8_t {
    Text,  ///< Lines for people, on stdout.
    Json,  ///< One JSON object for programs, on stdout.
};

/**
 * @brief What a spell found, and how it ended.
 */
struct Report {
    /**
     * @brief Whether the spell passed. It did not when it ended with an error.
     */
    bool hasPassed = false;

    /**
     * @brief The findings in any order.
     */
    std::vector<Finding> findings;

    /**
     * @brief The registered fixits. Findings refer to them by their one-based position.
     */
    std::vector<Fixit> fixits;
};

/**
 * @brief What the text form of findings adds for people who read it on a terminal.
 */
struct TextStyle {
    /**
     * @brief Whether the source line follows each finding, with a marker below the code it is about.
     */
    bool hasSource = false;

    /**
     * @brief Whether the text is colored.
     */
    bool isColored = false;
};

/**
 * @brief Finds the name of a severity.
 *
 * @param severity The severity
 * @return Its name in `kSeverityNames`
 */
std::string_view
severityName(Severity severity);

/**
 * @brief Writes findings as text, ordered by file, position, and rule.
 *
 * Each starts with a line that editors, terminals, and CI can link to its location:
 * `file:line:column: severity: message [check/rule]`, without the column if it is not known, and without the check if it is
 * not known or named like the rule. Files in the current directory are named relative to it.
 *
 * @param findings The findings in any order
 * @param style What to add
 * @return The lines, each with its newline
 */
std::string
toText(std::vector<Finding> findings, TextStyle style);

/**
 * @brief Shows findings to the user on stdout, and then how many there are as a message.
 *
 * @param findings The findings in any order
 */
void
report(std::vector<Finding> findings);

/**
 * @brief Writes a report as a JSON object, with the findings ordered as `toText` orders them.
 *
 * Files in the current directory are named relative to it.
 *
 * @param report The report
 * @return The JSON text in one line
 */
std::string
toJson(Report report);

}  // namespace vibe::render
