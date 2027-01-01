#pragma once

#include "render/finding.hpp"

#include <string>
#include <vector>

namespace vibe::render {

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

}  // namespace vibe::render
