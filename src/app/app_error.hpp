#pragma once

#include <strong_type/equality.hpp>
#include <strong_type/ostreamable.hpp>
#include <strong_type/type.hpp>

#include <string>

namespace vibe::app {

/**
 * @brief Why a `vibe` command could not run, as the message shown to the user.
 */
using AppError = strong::type<std::string, struct app_error_t, strong::equality, strong::ostreamable>;

}  // namespace vibe::app
