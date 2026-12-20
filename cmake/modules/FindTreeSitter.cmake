# Find the core TreeSitter library and headers This module expects tree-sitter
# to be provided by the environment (e.g., Nix) and its path to be discoverable
# via CMAKE_PREFIX_PATH.
#
# Defines: - TreeSitter::TreeSitter, the library target (IMPORTED UNKNOWN) -
# TreeSitter_FOUND - TREE_SITTER_INCLUDE_DIR - TREE_SITTER_LIBRARY

find_path(
  TREE_SITTER_INCLUDE_DIR
  NAMES tree_sitter/api.h
  HINTS ENV CMAKE_PREFIX_PATH ${CMAKE_PREFIX_PATH}
  PATH_SUFFIXES include
  DOC "Path to the TreeSitter include directory (containing tree_sitter/api.h)")

if(NOT TREE_SITTER_INCLUDE_DIR)
  message(
    WARNING
      "FindTreeSitter.cmake: Could not find tree_sitter/api.h. Check CMAKE_PREFIX_PATH and ensure tree-sitter package provides includes."
  )
endif()

find_library(
  TREE_SITTER_LIBRARY
  NAMES tree-sitter libtree-sitter
  HINTS ENV CMAKE_PREFIX_PATH ${CMAKE_PREFIX_PATH}
  PATH_SUFFIXES lib lib64
  DOC "Path to the TreeSitter library file")

if(NOT TREE_SITTER_LIBRARY)
  message(
    WARNING
      "FindTreeSitter.cmake: Could not find tree-sitter library (libtree-sitter.so/a). Check CMAKE_PREFIX_PATH and ensure tree-sitter package provides the library."
  )
endif()

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(
  TreeSitter
  REQUIRED_VARS
    TREE_SITTER_LIBRARY
    TREE_SITTER_INCLUDE_DIR
    REASON_FAILURE_MESSAGE
    "Core TreeSitter library or headers not found. Ensure 'tree-sitter' is in Nix buildInputs and CMAKE_PREFIX_PATH is correctly set."
)

if(TreeSitter_FOUND AND NOT TARGET TreeSitter::TreeSitter)
  add_library(TreeSitter::TreeSitter UNKNOWN IMPORTED)
  set_target_properties(
    TreeSitter::TreeSitter
    PROPERTIES IMPORTED_LOCATION "${TREE_SITTER_LIBRARY}"
               INTERFACE_INCLUDE_DIRECTORIES "${TREE_SITTER_INCLUDE_DIR}")
endif()

mark_as_advanced(TREE_SITTER_INCLUDE_DIR TREE_SITTER_LIBRARY)
