# Find the strong_type library (header-only)
#
# This module defines: - strong_type::strong_type, the interface library target

find_path(
  STRONG_TYPE_INCLUDE_DIR
  NAMES strong_type/strong_type.hpp
  PATH_SUFFIXES include)

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(strong_type
                                  REQUIRED_VARS STRONG_TYPE_INCLUDE_DIR)

if(strong_type_FOUND AND NOT TARGET strong_type::strong_type)
  add_library(strong_type::strong_type INTERFACE IMPORTED)
  set_target_properties(
    strong_type::strong_type PROPERTIES INTERFACE_INCLUDE_DIRECTORIES
                                        "${STRONG_TYPE_INCLUDE_DIR}")
endif()

mark_as_advanced(STRONG_TYPE_INCLUDE_DIR)
