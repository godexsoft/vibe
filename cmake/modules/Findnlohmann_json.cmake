# Find the nlohmann_json library (header-only)
#
# This module defines: - nlohmann_json::nlohmann_json, the interface library
# target

find_path(
  NLOHMANN_JSON_INCLUDE_DIR
  NAMES nlohmann/json.hpp
  PATH_SUFFIXES include REQUIRED)

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(nlohmann_json
                                  REQUIRED_VARS NLOHMANN_JSON_INCLUDE_DIR)

if(nlohmann_json_FOUND AND NOT TARGET nlohmann_json::nlohmann_json)
  add_library(nlohmann_json::nlohmann_json INTERFACE IMPORTED)
  set_target_properties(
    nlohmann_json::nlohmann_json PROPERTIES INTERFACE_INCLUDE_DIRECTORIES
                                            "${NLOHMANN_JSON_INCLUDE_DIR}")
endif()

mark_as_advanced(NLOHMANN_JSON_INCLUDE_DIR)
