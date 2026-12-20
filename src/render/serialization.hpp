#pragma once

#include "core/types.hpp"

#include <inja/inja.hpp>

namespace vibe {

/**
 * @brief JSON keys shared by context serialization and report consumers.
 * @ingroup vibe_render
 */
namespace serialization::keys {

/**
 * @brief The documentation coverage percentage in the statistics object.
 */
inline constexpr auto kCoverage = "coverage";

/**
 * @brief The statistics object in a serialized context.
 */
inline constexpr auto kStatistics = "statistics";

}  // namespace serialization::keys

// nlohmann/json finds these by argument-dependent lookup, which fixes the name `to_json`.
// NOLINTBEGIN(readability-identifier-naming)
/**
 * @brief Declares the JSON serializer of one model type.
 *
 * @param Type The model type
 */
#define VIBE_DECLARE_TO_JSON(Type) void to_json(inja::json& json, Type const& value);
VIBE_SERIALIZED_MODEL_TYPES(VIBE_DECLARE_TO_JSON)
#undef VIBE_DECLARE_TO_JSON
// NOLINTEND(readability-identifier-naming)

}  // namespace vibe
