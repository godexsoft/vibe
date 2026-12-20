# Find the inja template library (header-only)
#
# This module defines: - inja::inja, the interface library target

find_path(
  INJA_INCLUDE_DIR
  NAMES inja/inja.hpp
  PATH_SUFFIXES include)

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(inja REQUIRED_VARS INJA_INCLUDE_DIR)

if(inja_FOUND AND NOT TARGET inja::inja)
  # Find nlohmann_json first
  find_package(nlohmann_json REQUIRED)

  add_library(inja::inja INTERFACE IMPORTED)
  set_target_properties(
    inja::inja
    PROPERTIES INTERFACE_INCLUDE_DIRECTORIES "${INJA_INCLUDE_DIR}"
               INTERFACE_LINK_LIBRARIES "nlohmann_json::nlohmann_json"
               INTERFACE_COMPILE_DEFINITIONS "INJA_USE_EXTERNAL_JSON")
endif()

mark_as_advanced(INJA_INCLUDE_DIR)
