# Mull mutation testing. Include after all targets are defined.
if(NOT ENABLE_MUTATION)
  return()
endif()

if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  message(FATAL_ERROR "ENABLE_MUTATION needs Clang; use the mutation dev shell")
endif()

find_program(MULL_RUNNER mull-runner REQUIRED)

string(REGEX MATCH "^[0-9]+" _llvm_major "${CMAKE_CXX_COMPILER_VERSION}")
get_filename_component(_mull_prefix "${MULL_RUNNER}" DIRECTORY)
get_filename_component(_mull_prefix "${_mull_prefix}" DIRECTORY)
find_file(
  MULL_IR_FRONTEND mull-ir-frontend-${_llvm_major}
  PATHS "${_mull_prefix}/lib"
  NO_DEFAULT_PATH)
if(NOT MULL_IR_FRONTEND)
  message(FATAL_ERROR "No mull-ir-frontend-${_llvm_major} in "
                      "${_mull_prefix}/lib; use the mutation dev shell")
endif()

# The plugin runs on clang's own libLLVM, so the release must match exactly.
file(
  STRINGS "${MULL_IR_FRONTEND}" _plugin_llvm
  REGEX "mull-plugin-llvm:[0-9.]+"
  LIMIT_COUNT 1)
string(REGEX MATCH "[0-9.]+$" _plugin_llvm "${_plugin_llvm}")
if(NOT _plugin_llvm VERSION_EQUAL CMAKE_CXX_COMPILER_VERSION)
  message(FATAL_ERROR "${MULL_IR_FRONTEND} is for LLVM '${_plugin_llvm}', "
                      "not clang ${CMAKE_CXX_COMPILER_VERSION}")
endif()

string(REGEX REPLACE "([][+.*()^$?|\\\\])" "\\\\\\1" VIBE_MULL_SOURCE_REGEX
                     "${CMAKE_SOURCE_DIR}")
set(VIBE_MULL_CONFIG "${CMAKE_BINARY_DIR}/mull.yml")
configure_file("${CMAKE_SOURCE_DIR}/cmake/mull.yml.in" "${VIBE_MULL_CONFIG}"
               @ONLY)

add_library(vibe_mutation INTERFACE)
target_compile_options(vibe_mutation INTERFACE -fpass-plugin=${MULL_IR_FRONTEND}
                                               -g -grecord-command-line)
target_link_libraries(vibe_options INTERFACE vibe_mutation)
target_link_libraries(vibe_lib PRIVATE vibe_mutation)

# The plugin reads mull.yml while compiling, so ccache must hash it too.
foreach(target vibe_lib vibe vibe_tests)
  get_target_property(_launcher ${target} CXX_COMPILER_LAUNCHER)
  if(NOT _launcher)
    set(_launcher "")
  endif()
  set_property(
    TARGET ${target}
    PROPERTY CXX_COMPILER_LAUNCHER
             ${CMAKE_COMMAND}
             -E
             env
             MULL_CONFIG=${VIBE_MULL_CONFIG}
             CCACHE_EXTRAFILES=${VIBE_MULL_CONFIG}
             ${_launcher})
  get_target_property(_sources ${target} SOURCES)
  set_property(
    SOURCE ${_sources}
    APPEND
    PROPERTY OBJECT_DEPENDS "${VIBE_MULL_CONFIG}")
endforeach()

# Every mutant repeats the tests. These start so many threads that they take
# most of the time of a run, so mull.yml.in leaves out the sources they cover.
set(_mutation_filter
    "--gtest_filter=-Relic*:ProjectUpdateTest.AnswersLikeANewProjectAfterAnyChange"
)

# The default result cache lives in the nix shell's temporary directory.
set(_mutation_dir "${CMAKE_BINARY_DIR}/mutation")
add_custom_target(
  mutation
  COMMAND ${CMAKE_COMMAND} -E rm -rf ${_mutation_dir}/scratch
  COMMAND ${CMAKE_COMMAND} -E make_directory ${_mutation_dir}/scratch
  COMMAND
    ${CMAKE_COMMAND} -E env MULL_CONFIG=${VIBE_MULL_CONFIG} ${MULL_RUNNER}
    --allow-surviving --cache-path ${_mutation_dir}/cache.sqlite --reporters IDE
    --reporters Elements --report-dir ${_mutation_dir} --report-name vibe_tests
    --test-program ${CMAKE_SOURCE_DIR}/cmake/mull-isolate.py
    $<TARGET_FILE:vibe_tests> -- ${_mutation_dir}/scratch
    $<TARGET_FILE:vibe_tests> ${_mutation_filter}
  COMMAND ${CMAKE_COMMAND} -E rm -rf ${_mutation_dir}/scratch
  WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
  DEPENDS vibe_tests
  COMMENT "Running vibe_tests against each mutant"
  USES_TERMINAL VERBATIM)
