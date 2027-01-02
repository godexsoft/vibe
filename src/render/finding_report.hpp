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
    Text,  ///< Messages for people, on stderr.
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
 * @brief Finds the name of a severity.
 *
 * @param severity The severity
 * @return Its name in `kSeverityNames`
 */
std::string_view
severityName(Severity severity);

/**
 * @brief Describes a finding in one line that editors and CI can link to its location.
 *
 * @param finding The finding
 * @return `file:line:column: rule: message`, without the column if it is not known
 */
std::string
describe(Finding const& finding);

/**
 * @brief Writes findings as messages, ordered by file, position, and rule.
 *
 * @param findings The findings in any order
 */
void
report(std::vector<Finding> findings);

/**
 * @brief Writes a report as a JSON object, with the findings ordered as `report` orders them.
 *
 * Files in the current directory are named relative to it.
 *
 * @param report The report
 * @return The JSON text in one line
 */
std::string
toJson(Report report);

}  // namespace vibe::render
