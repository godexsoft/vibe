# LLVM source-based coverage. Include after all tests are added.
if(NOT ENABLE_COVERAGE)
  return()
endif()

if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  message(FATAL_ERROR "ENABLE_COVERAGE needs Clang; use the clang dev shell")
endif()

find_program(LLVM_PROFDATA llvm-profdata REQUIRED)
find_program(LLVM_COV llvm-cov REQUIRED)

add_library(vibe_coverage INTERFACE)
# Atomic counters: tests run on the stdexec thread pool.
target_compile_options(
  vibe_coverage INTERFACE -fprofile-instr-generate -fcoverage-mapping
                          -fprofile-update=atomic)
target_link_options(vibe_coverage INTERFACE -fprofile-instr-generate)
target_link_libraries(vibe_options INTERFACE vibe_coverage)
target_link_libraries(vibe_lib PRIVATE vibe_coverage)

set(VIBE_PROFILE_DIR "${CMAKE_BINARY_DIR}/profiles")
get_property(
  _vibe_tests
  DIRECTORY
  PROPERTY TESTS)
# One profile per process, outside the tests' working directories.
set_property(
  TEST ${_vibe_tests}
  APPEND
  PROPERTY ENVIRONMENT_MODIFICATION
           "LLVM_PROFILE_FILE=set:${VIBE_PROFILE_DIR}/%p.profraw")

add_custom_target(
  coverage
  COMMAND
    ${CMAKE_COMMAND} -DCTEST=${CMAKE_CTEST_COMMAND}
    -DLLVM_PROFDATA=${LLVM_PROFDATA} -DLLVM_COV=${LLVM_COV}
    -DBINARY_DIR=${CMAKE_BINARY_DIR} -DPROFILE_DIR=${VIBE_PROFILE_DIR}
    -DSOURCE_DIR=${CMAKE_SOURCE_DIR}/src -DVIBE=$<TARGET_FILE:vibe>
    -DVIBE_TESTS=$<TARGET_FILE:vibe_tests> -P
    ${CMAKE_SOURCE_DIR}/cmake/CoverageReport.cmake
  DEPENDS vibe vibe_tests
  COMMENT "Running tests and writing coverage.lcov"
  USES_TERMINAL VERBATIM)
