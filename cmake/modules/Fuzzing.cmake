# Fuzz targets in fuzz/. Every build replays their corpus and regressions
# through ctest. With ENABLE_FUZZING (Clang only) they link libFuzzer instead,
# and the library is built with coverage feedback, ASan, and UBSan.
set(VIBE_FUZZ_TARGETS doc_comment scan)

if(ENABLE_FUZZING)
  if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "ENABLE_FUZZING needs Clang; use the clang dev shell")
  endif()

  if(ENABLE_ASAN
     OR ENABLE_UBSAN
     OR ENABLE_TSAN)
    message(
      FATAL_ERROR
        "ENABLE_FUZZING already enables ASan and UBSan; drop ENABLE_*SAN")
  endif()

  set(_vibe_fuzz_sanitizers address,undefined)
  target_compile_options(
    vibe_sanitizers
    INTERFACE -fsanitize=fuzzer-no-link,${_vibe_fuzz_sanitizers}
              -fno-sanitize-recover=undefined -fno-omit-frame-pointer -g)
  target_link_options(vibe_sanitizers INTERFACE
                      -fsanitize=fuzzer-no-link,${_vibe_fuzz_sanitizers})
endif()

if(ENABLE_FUZZING)
  # The Linux clang shell provides a libFuzzer built with libc++, because
  # clang's own runtime there uses libstdc++. Elsewhere, -fsanitize=fuzzer links
  # clang's runtime.
  find_library(VIBE_LIBFUZZER Fuzzer)
endif()

foreach(_target IN LISTS VIBE_FUZZ_TARGETS)
  set(_executable vibe_fuzz_${_target})
  add_executable(${_executable} fuzz/${_target}_fuzzer.cpp)
  target_link_libraries(${_executable} PRIVATE vibe_lib vibe_options)
  if(ENABLE_FUZZING AND VIBE_LIBFUZZER)
    target_link_libraries(${_executable} PRIVATE ${VIBE_LIBFUZZER})
  elseif(ENABLE_FUZZING)
    target_link_options(${_executable} PRIVATE -fsanitize=fuzzer)
  else()
    target_sources(${_executable} PRIVATE fuzz/replay_main.cpp)
  endif()

  # -runs=0 makes libFuzzer execute each saved input once and exit; the replay
  # driver ignores it.
  add_test(
    NAME fuzz_replay_${_target}
    COMMAND ${_executable} -runs=0 fuzz/corpus/${_target}
            fuzz/regressions/${_target}
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
endforeach()
