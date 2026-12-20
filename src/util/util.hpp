#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace vibe::util {

/**
 * @brief Splits a qualified name at each `::`.
 *
 * @param namespaceName A name such as `outer::inner`
 * @return The components, such as `outer` and `inner`
 */
std::vector<std::string>
splitNamespace(std::string_view namespaceName);

/**
 * @brief Removes the leading `*` decoration of each comment line.
 *
 * @param codeContent Text extracted from a block comment
 * @return The text with each line's leading whitespace and `* ` removed when the line starts with `*`
 */
std::string
normalizeContent(std::string const& codeContent);

}  // namespace vibe::util
