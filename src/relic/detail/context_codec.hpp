#pragma once

#include "core/types.hpp"

#include <cstddef>
#include <expected>
#include <string>
#include <vector>

namespace vibe::relic::detail {

/**
 * @brief Encodes a context as parts that can be decoded in parallel.
 *
 * @param context The context
 * @param count The number of parts, at least one
 * @return The encoded parts, in order
 */
std::vector<std::string>
encodeParts(Context const& context, std::size_t count);

/**
 * @brief Restores a context from all of its parts.
 *
 * @param parts The parts in the order `encodeParts` returned them; their bytes are released as they are decoded
 * @return The context, or a description of why a part cannot be used
 */
std::expected<Context, std::string>
decodeParts(std::vector<std::string> parts);

}  // namespace vibe::relic::detail
