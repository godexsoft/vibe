# Find the argparse library
#
# This module defines: - argparse::argparse, the interface library target

find_path(
  ARGPARSE_INCLUDE_DIR
  NAMES argparse/argparse.hpp
  PATH_SUFFIXES include REQUIRED)

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(argparse REQUIRED_VARS ARGPARSE_INCLUDE_DIR)

if(argparse_FOUND AND NOT TARGET argparse::argparse)
  add_library(argparse::argparse INTERFACE IMPORTED)
  set_target_properties(
    argparse::argparse PROPERTIES INTERFACE_INCLUDE_DIRECTORIES
                                  "${ARGPARSE_INCLUDE_DIR}")
endif()

mark_as_advanced(ARGPARSE_INCLUDE_DIR)
