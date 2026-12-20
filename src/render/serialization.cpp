#include "render/serialization.hpp"

#include "core/types.hpp"
#include "render/context_schema.hpp"
#include "render/json_value.hpp"

namespace vibe {

// nlohmann/json requires these overloads for model values inside containers.
// NOLINTBEGIN(readability-identifier-naming)
#define VIBE_DEFINE_TO_JSON(Type)                      \
    void to_json(inja::json& json, Type const& value)  \
    {                                                  \
        serialization::detail::JsonValue output(json); \
        serialization::detail::write(output, value);   \
    }
VIBE_SERIALIZED_MODEL_TYPES(VIBE_DEFINE_TO_JSON)
#undef VIBE_DEFINE_TO_JSON
// NOLINTEND(readability-identifier-naming)

}  // namespace vibe
