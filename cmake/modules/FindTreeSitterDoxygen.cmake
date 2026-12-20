# Find the Tree-Sitter Doxygen grammar source directory provided by Nix and
# build the library target 'tree_sitter_doxygen'.
#
# This module defines: - tree_sitter_doxygen, the STATIC library target built
# from source. - TreeSitterDoxygen_FOUND, indicates whether the source was
# found. - TREE_SITTER_DOXYGEN_SOURCE_DIR, the path to the grammar source code.

find_path(
  TREE_SITTER_DOXYGEN_SOURCE_DIR
  NAMES parser.c scanner.c
  PATH_SUFFIXES tree_sitter_doxygen/src
  DOC "Path to the tree-sitter-doxygen source directory (specifically the 'src' subdir)"
)

find_package(TreeSitter REQUIRED)

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(
  TreeSitterDoxygen
  REQUIRED_VARS
    TREE_SITTER_DOXYGEN_SOURCE_DIR
    TreeSitter_FOUND
    REASON_FAILURE_MESSAGE
    "Could not find the tree-sitter-doxygen source directory (expected 'src' dir from Nix derivation) or the core TreeSitter library."
)

if(TreeSitterDoxygen_FOUND AND NOT TARGET tree_sitter_doxygen)
  add_library(
    tree_sitter_doxygen STATIC ${TREE_SITTER_DOXYGEN_SOURCE_DIR}/parser.c
                               ${TREE_SITTER_DOXYGEN_SOURCE_DIR}/scanner.c)

  target_include_directories(tree_sitter_doxygen SYSTEM
                             PUBLIC ${TREE_SITTER_DOXYGEN_SOURCE_DIR})

  target_link_libraries(tree_sitter_doxygen PUBLIC TreeSitter::TreeSitter)
  set_property(TARGET tree_sitter_doxygen PROPERTY POSITION_INDEPENDENT_CODE ON)

else()
  if(TARGET tree_sitter_doxygen)
    message(
      STATUS
        "FindTreeSitterDoxygen.cmake: Target 'tree_sitter_doxygen' already exists."
    )
  elseif(NOT TreeSitter_FOUND)
    message(
      WARNING
        "FindTreeSitterDoxygen.cmake: Cannot define target 'tree_sitter_doxygen' because TreeSitter core library was not found."
    )
  elseif(NOT TREE_SITTER_DOXYGEN_SOURCE_DIR)
    message(
      WARNING
        "FindTreeSitterDoxygen.cmake: Cannot define target 'tree_sitter_doxygen' because source directory was not found."
    )
  endif()
endif()

mark_as_advanced(TREE_SITTER_DOXYGEN_SOURCE_DIR)
