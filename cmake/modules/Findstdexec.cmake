# Find the stdexec library (header-only)
#
# This module defines: - stdexec::stdexec, the interface library target

find_path(
  STDEXEC_INCLUDE_DIR
  NAMES stdexec/execution.hpp
  PATH_SUFFIXES include)

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(stdexec REQUIRED_VARS STDEXEC_INCLUDE_DIR)

if(stdexec_FOUND AND NOT TARGET stdexec::stdexec)
  add_library(stdexec::stdexec INTERFACE IMPORTED)
  set_target_properties(
    stdexec::stdexec PROPERTIES INTERFACE_INCLUDE_DIRECTORIES
                                "${STDEXEC_INCLUDE_DIR}")
endif()

mark_as_advanced(STDEXEC_INCLUDE_DIR)
