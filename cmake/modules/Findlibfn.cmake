# Find the libfn (functional) library
#
# This module defines: - libfn::libfn, the interface library target

find_path(
  LIBFN_INCLUDE_DIR
  NAMES fn/expected.hpp
  PATH_SUFFIXES include REQUIRED)

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(libfn REQUIRED_VARS LIBFN_INCLUDE_DIR)

if(libfn_FOUND AND NOT TARGET libfn::libfn)
  add_library(libfn::libfn INTERFACE IMPORTED)
  set_target_properties(libfn::libfn PROPERTIES INTERFACE_INCLUDE_DIRECTORIES
                                                "${LIBFN_INCLUDE_DIR}")
endif()

mark_as_advanced(LIBFN_INCLUDE_DIR)
