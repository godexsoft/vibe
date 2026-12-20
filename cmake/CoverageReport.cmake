# Run by the `coverage` target in script mode.
file(REMOVE_RECURSE "${PROFILE_DIR}")

execute_process(COMMAND "${CTEST}" --test-dir "${BINARY_DIR}"
                        --output-on-failure COMMAND_ERROR_IS_FATAL ANY)

set(_profdata "${BINARY_DIR}/coverage.profdata")
execute_process(COMMAND "${LLVM_PROFDATA}" merge -sparse "${PROFILE_DIR}" -o
                        "${_profdata}" COMMAND_ERROR_IS_FATAL ANY)

set(_cov_args -instr-profile=${_profdata} "${VIBE}" -object "${VIBE_TESTS}"
              -sources "${SOURCE_DIR}")

execute_process(
  COMMAND "${LLVM_COV}" export -format=lcov ${_cov_args}
  OUTPUT_FILE "${BINARY_DIR}/coverage.lcov" COMMAND_ERROR_IS_FATAL ANY)

execute_process(COMMAND "${LLVM_COV}" report ${_cov_args}
                        COMMAND_ERROR_IS_FATAL ANY)
message(STATUS "Wrote ${BINARY_DIR}/coverage.lcov")
