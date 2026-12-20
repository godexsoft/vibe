# Find the Tree-Sitter C++ grammar source directory provided by Nix and build
# the library target 'tree_sitter_cpp'.
#
# This module defines: - tree_sitter_cpp, the STATIC library target built from
# source. - TreeSitterCpp_FOUND, indicates whether the source was found. -
# TREE_SITTER_CPP_SOURCE_DIR, the path to the grammar source code.

find_path(
  TREE_SITTER_CPP_SOURCE_DIR
  NAMES parser.c scanner.c # Look for key source files within the directory
  PATH_SUFFIXES tree_sitter_cpp/src
  DOC "Path to the tree-sitter-cpp source directory (specifically the 'src' subdir)"
)

find_package(TreeSitter REQUIRED)

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(
  TreeSitterCpp
  REQUIRED_VARS
    TREE_SITTER_CPP_SOURCE_DIR
    TreeSitter_FOUND
    REASON_FAILURE_MESSAGE
    "Could not find the tree-sitter-cpp source directory (expected 'src' dir from Nix derivation) or the core TreeSitter library."
)

if(TreeSitterCpp_FOUND AND NOT TARGET tree_sitter_cpp)
  add_library(tree_sitter_cpp STATIC ${TREE_SITTER_CPP_SOURCE_DIR}/parser.c
                                     ${TREE_SITTER_CPP_SOURCE_DIR}/scanner.c)

  target_include_directories(tree_sitter_cpp SYSTEM
                             PUBLIC ${TREE_SITTER_CPP_SOURCE_DIR})

  target_link_libraries(tree_sitter_cpp PUBLIC TreeSitter::TreeSitter)
  set_property(TARGET tree_sitter_cpp PROPERTY POSITION_INDEPENDENT_CODE ON)

else()
  if(TARGET tree_sitter_cpp)
    message(
      STATUS "FindTreeSitterCpp.cmake: Target 'tree_sitter_cpp' already exists."
    )
  elseif(NOT TreeSitter_FOUND)
    message(
      WARNING
        "FindTreeSitterCpp.cmake: Cannot define target 'tree_sitter_cpp' because TreeSitter core library was not found."
    )
  elseif(NOT TREE_SITTER_CPP_SOURCE_DIR)
    message(
      WARNING
        "FindTreeSitterCpp.cmake: Cannot define target 'tree_sitter_cpp' because source directory was not found."
    )
  endif()
endif()

mark_as_advanced(TREE_SITTER_CPP_SOURCE_DIR)
