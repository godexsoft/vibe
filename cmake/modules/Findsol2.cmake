# Find the sol2 library
#
# This module defines: - sol2::sol2, the interface library target

find_path(
  SOL2_INCLUDE_DIR
  NAMES sol/sol.hpp
  PATH_SUFFIXES include REQUIRED)

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(sol2 REQUIRED_VARS SOL2_INCLUDE_DIR)

if(sol2_FOUND AND NOT TARGET sol2::sol2)
  add_library(sol2::sol2 INTERFACE IMPORTED)
  set_target_properties(sol2::sol2 PROPERTIES INTERFACE_INCLUDE_DIRECTORIES
                                              "${SOL2_INCLUDE_DIR}")
endif()

mark_as_advanced(SOL2_INCLUDE_DIR)
