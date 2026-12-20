# Runs clang-tidy on every translation unit as it compiles when ENABLE_LINT is
# on. The binary comes from the Nix clang shell; set VIBE_CLANG_TIDY_BIN to use
# another one.
if(NOT ENABLE_LINT)
  return()
endif()

if(DEFINED ENV{VIBE_CLANG_TIDY_BIN})
  set(_clang_tidy_bin "$ENV{VIBE_CLANG_TIDY_BIN}")
  if(NOT EXISTS "${_clang_tidy_bin}" OR IS_DIRECTORY "${_clang_tidy_bin}")
    message(FATAL_ERROR "VIBE_CLANG_TIDY_BIN=${_clang_tidy_bin} is not a file")
  endif()
else()
  find_program(_clang_tidy_bin NAMES clang-tidy REQUIRED)
endif()

set(CMAKE_CXX_CLANG_TIDY "${_clang_tidy_bin};--quiet")
message(STATUS "Running clang-tidy during the build: ${_clang_tidy_bin}")
