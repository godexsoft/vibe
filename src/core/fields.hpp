#pragma once

#include "core/detail/fields.hpp"

namespace vibe::core {

/**
 * @brief Calls a visitor once with all fields of a struct of the model, in the order of their declaration.
 *
 * This is for code that treats all fields alike, such as saving, restoring, and comparing.
 *
 * @tparam Struct The struct, which can be const
 * @tparam Visitor The type of the visitor
 * @param value The struct
 * @param visit Receives a reference to each field
 */
template <class Struct, class Visitor>
    requires requires(Struct& value, Visitor const& visit) { detail::visitFields(value, visit); }
void
visitFields(Struct& value, Visitor const& visit)
{
    detail::visitFields(value, visit);
}

}  // namespace vibe::core
