cmake_minimum_required(VERSION 3.26)
find_package(Git QUIET)
if(Git_FOUND AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/.git")
  execute_process(
    COMMAND "${GIT_EXECUTABLE}" describe --tags --exact-match --dirty --match
            "v[0-9]*"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    OUTPUT_VARIABLE VIBE_GIT_TAG
    OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
endif()
if(NOT DEFINED VIBE_BUILD_VERSION)
  if(Git_FOUND AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/.git")
    if(VIBE_GIT_TAG MATCHES
       "^v([0-9]+\\.[0-9]+\\.[0-9]+(-b[0-9]+|-rc[0-9]+)?)$")
      set(VIBE_BUILD_VERSION "${CMAKE_MATCH_1}")
    else()
      execute_process(
        COMMAND "${GIT_EXECUTABLE}" rev-parse --short=12 HEAD
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        OUTPUT_VARIABLE VIBE_SOURCE_REVISION
        OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
      if(NOT VIBE_SOURCE_REVISION)
        set(VIBE_SOURCE_REVISION "unknown")
      endif()
      set(VIBE_BUILD_VERSION "dev-${VIBE_SOURCE_REVISION}")
      execute_process(
        COMMAND "${GIT_EXECUTABLE}" status --porcelain --untracked-files=no
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        OUTPUT_VARIABLE VIBE_GIT_CHANGES
        OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
      if(VIBE_GIT_CHANGES)
        string(APPEND VIBE_BUILD_VERSION "-dirty")
      endif()
    endif()
  else()
    set(VIBE_BUILD_VERSION "dev-unknown")
  endif()
endif()
if(VIBE_BUILD_VERSION MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+(-b[0-9]+|-rc[0-9]+)?$"
   AND Git_FOUND
   AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/.git"
   AND NOT VIBE_GIT_TAG STREQUAL "v${VIBE_BUILD_VERSION}")
  message(
    FATAL_ERROR
      "Release version ${VIBE_BUILD_VERSION} requires a clean matching Git tag")
endif()
set(VIBE_PROJECT_VERSION "0.0.0")
if(VIBE_BUILD_VERSION MATCHES
   "^([0-9]+\\.[0-9]+\\.[0-9]+)(-b[0-9]+|-rc[0-9]+)?$")
  set(VIBE_PROJECT_VERSION "${CMAKE_MATCH_1}")
endif()
project(
  Vibe
  VERSION ${VIBE_PROJECT_VERSION}
  LANGUAGES C CXX)
message(STATUS "Vibe build version: ${VIBE_BUILD_VERSION}")
include(GNUInstallDirs)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
# List implicit include directories in compile_commands.json for clangd.
set(CMAKE_CXX_STANDARD_INCLUDE_DIRECTORIES
    ${CMAKE_CXX_IMPLICIT_INCLUDE_DIRECTORIES})

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(ENABLE_ASAN "Enable Address Sanitizer" OFF)
option(ENABLE_UBSAN "Enable Undefined Behavior Sanitizer" OFF)
option(ENABLE_TSAN "Enable Thread Sanitizer" OFF)
option(ENABLE_LINT "Run clang-tidy on each file while compiling" OFF)
option(ENABLE_COVERAGE "Instrument for LLVM source-based coverage (Clang only)"
       OFF)
option(ENABLE_MUTATION
       "Build with Mull mutants for mutation testing (Clang only)" OFF)
option(ENABLE_FUZZING
       "Build the fuzz targets with libFuzzer, ASan, and UBSan (Clang only)"
       OFF)

if(ENABLE_ASAN AND ENABLE_TSAN)
  message(FATAL_ERROR "Cannot enable both ASan and TSan simultaneously")
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake/modules")
include(ClangTidy)

# Dependencies are provided by the Nix development shells.
find_package(nlohmann_json REQUIRED)
find_package(inja REQUIRED)
find_package(spdlog REQUIRED)
find_package(strong_type REQUIRED) # Uses custom derivation
find_package(libfn REQUIRED) # Uses custom derivation
find_package(stdexec REQUIRED) # Uses custom derivation
find_package(argparse REQUIRED)
find_package(Lua 5.4 REQUIRED) # Specify version for clarity
find_package(sol2 REQUIRED)
find_package(cmark 0.30 CONFIG REQUIRED)
find_package(ftxui 7 CONFIG REQUIRED)
find_package(TreeSitter REQUIRED)

# Tree-sitter grammars (built by Nix)
find_package(TreeSitterCpp REQUIRED) # Uses custom derivation
find_package(TreeSitterDoxygen REQUIRED) # Uses custom derivation

# Testing dependencies
find_package(GTest REQUIRED)

add_library(vibe_options INTERFACE)
add_library(vibe_sanitizers INTERFACE)
target_link_libraries(vibe_options INTERFACE vibe_sanitizers)

# Apply sanitizer options
if(ENABLE_ASAN)
  target_compile_options(
    vibe_sanitizers INTERFACE -fsanitize=address -fno-omit-frame-pointer
                              -fno-common -g)
  target_link_options(vibe_sanitizers INTERFACE -fsanitize=address)
elseif(ENABLE_UBSAN)
  target_compile_options(vibe_sanitizers INTERFACE -fsanitize=undefined
                                                   -fno-omit-frame-pointer -g)
  target_link_options(vibe_sanitizers INTERFACE -fsanitize=undefined)
elseif(ENABLE_TSAN)
  target_compile_options(vibe_sanitizers INTERFACE -fsanitize=thread
                                                   -fno-omit-frame-pointer -g)
  target_link_options(vibe_sanitizers INTERFACE -fsanitize=thread)
endif()

if(ENABLE_ASAN
   OR ENABLE_UBSAN
   OR ENABLE_TSAN)
  target_compile_options(vibe_sanitizers INTERFACE -Wno-error)
endif()

add_library(
  vibe_lib
  src/core/execution.cpp
  src/core/profile.cpp
  src/core/warnings.cpp
  src/analysis/type_ref.cpp
  src/analysis/detail/type_parser.cpp
  src/analysis/syntax.cpp
  src/analysis/model_index.cpp
  src/analysis/resolver.cpp
  src/analysis/flow.cpp
  src/analysis/project.cpp
  src/analysis/clean_files.cpp
  src/analysis/detail/input_update.cpp
  src/relic/file_scan.cpp
  src/relic/scan_key.cpp
  src/relic/store.cpp
  src/relic/detail/cache_directory.cpp
  src/relic/detail/context_codec.cpp
  src/relic/detail/relic_file.cpp
  src/live/event_source.cpp
  src/live/file_watch.cpp
  src/live/input_reader.cpp
  src/analysis/discovery.cpp
  src/analysis/compilation_database.cpp
  src/analysis/branch_states.cpp
  src/analysis/detail/branch_expression.cpp
  src/render/serialization.cpp
  src/context/declaration_comparison.cpp
  src/context/declaration_digests.cpp
  src/context/detail/declaration_text.cpp
  src/context/context_merger.cpp
  src/context/documentation_resolver.cpp
  src/context/include_resolver.cpp
  src/context/detail/documentation_file_index.cpp
  src/context/detail/include_file_index.cpp
  src/context/detail/record_owners.cpp
  src/context/detail/binding_lookup.cpp
  src/context/detail/direct_lookup.cpp
  src/context/detail/reachability.cpp
  src/context/detail/scope_bindings.cpp
  src/context/scope_lookup.cpp
  src/context/specializations.cpp
  src/context/symbol_resolver.cpp
  src/context/type_identity.cpp
  src/render/template_engine.cpp
  src/render/finding_report.cpp
  src/render/html_escape.cpp
  src/parse/detail/class_struct.cpp
  src/parse/detail/comment.cpp
  src/parse/detail/doc_attachment.cpp
  src/parse/detail/concept.cpp
  src/parse/detail/enum.cpp
  src/parse/detail/function.cpp
  src/parse/detail/helpers.cpp
  src/parse/detail/include.cpp
  src/parse/detail/macro.cpp
  src/parse/detail/module.cpp
  src/parse/detail/namespace.cpp
  src/parse/detail/scope_manager.cpp
  src/parse/detail/type_alias.cpp
  src/parse/detail/variable.cpp
  src/parse/detail/doc_extractor.cpp
  src/parse/scanner.cpp
  src/parse/source_processing.cpp
  src/parse/source_scan.cpp
  src/parse/detail/context_extraction.cpp
  src/parse/detail/scan_relic.cpp
  src/parse/detail/scanned_file.cpp
  src/util/executable.cpp
  src/util/file_io.cpp
  src/util/file_pattern.cpp
  src/util/file_state.cpp
  src/util/detail/message_format.cpp
  src/util/util.cpp
  src/util/markdown.cpp
  src/lua/detail/conversions.cpp
  src/lua/detail/lua_value.cpp
  src/lua/detail/native_context_lua.cpp
  src/lua/detail/treesitter_bindings.cpp
  src/lua/detail/plain_value.cpp
  src/lua/detail/project_bindings.cpp
  src/lua/detail/event_bindings.cpp
  src/lua/detail/tui_bindings.cpp
  src/lua/lua_api.cpp
  src/lua/finding_session.cpp
  src/lua/fixit.cpp
  src/lua/lua_script_runner.cpp
  src/lua/lua_types.cpp
  src/util/output.cpp
  src/util/detail/output_controller.cpp
  src/app/application.cpp
  src/app/cast_command.cpp
  src/app/command_line.cpp
  src/app/relics_command.cpp
  src/app/spells_command.cpp
  src/app/spell_catalog.cpp)

target_include_directories(vibe_lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_definitions(vibe_lib PUBLIC VIBE_VERSION="${VIBE_BUILD_VERSION}")

# Link against targets found via find_package
target_link_libraries(
  vibe_lib
  PRIVATE vibe_sanitizers
  PUBLIC nlohmann_json::nlohmann_json
         inja::inja
         spdlog::spdlog
         strong_type::strong_type
         libfn::libfn
         stdexec::stdexec
         argparse::argparse
         sol2::sol2
         lua
         TreeSitter::TreeSitter
         tree_sitter_cpp
         tree_sitter_doxygen)
target_link_libraries(vibe_lib PRIVATE cmark::cmark ftxui::component ftxui::dom
                                       ftxui::screen)

add_executable(vibe src/main.cpp)
install(TARGETS vibe RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY spells/ DESTINATION ${CMAKE_INSTALL_DATADIR}/vibe/spells)
install(FILES LICENSE.md THIRD_PARTY_NOTICES.md src/util/gemoji-LICENSE
        DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/vibe)
install(DIRECTORY third_party/licenses/
        DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/vibe/third_party/licenses)
target_link_libraries(vibe PRIVATE vibe_lib vibe_options)

add_executable(
  vibe_tests
  tests/scanner_tests.cpp
  tests/doc_extractor_tests.cpp
  tests/template_tests.cpp
  tests/scope_manager_tests.cpp
  tests/utils_tests.cpp
  tests/file_pattern_tests.cpp
  tests/context_merger_tests.cpp
  tests/type_identity_tests.cpp
  tests/lua_api_tests.cpp
  tests/finding_tests.cpp
  tests/fixit_tests.cpp
  tests/treesitter_views_tests.cpp
  tests/spell_catalog_tests.cpp
  tests/command_line_tests.cpp
  tests/message_format_tests.cpp
  tests/execution_tests.cpp
  tests/analysis_tests.cpp
  tests/declaration_comparison_tests.cpp
  tests/declaration_digests_tests.cpp
  tests/clean_files_tests.cpp
  tests/file_state_tests.cpp
  tests/relic_codec_tests.cpp
  tests/relic_file_tests.cpp
  tests/relic_scan_tests.cpp
  tests/relic_store_tests.cpp
  tests/warnings_tests.cpp
  tests/project_update_tests.cpp
  tests/source_scan_tests.cpp
  tests/event_source_tests.cpp
  tests/file_watch_tests.cpp
  tests/input_reader_tests.cpp
  tests/scan_key_tests.cpp
  tests/checksum_tests.cpp
  tests/output_tests.cpp)

# Link tests against system/Nix-provided GTest
target_link_libraries(vibe_tests PRIVATE vibe_options vibe_lib GTest::gtest
                                         GTest::gmock GTest::gmock_main)

enable_testing()
add_test(NAME vibe_tests COMMAND vibe_tests)
add_test(NAME spells_listing COMMAND $<TARGET_FILE:vibe> spells)
set_tests_properties(
  spells_listing PROPERTIES WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
                            PASS_REGULAR_EXPRESSION "lint +spells/lint\\.lua")
add_test(NAME context_projection_cases
         COMMAND $<TARGET_FILE:vibe> cast --spell
                 tests/context_projection_cases.lua)
set_tests_properties(context_projection_cases
                     PROPERTIES WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME fixit_cases
         COMMAND $<TARGET_FILE:vibe> cast --spell tests/fixit_cases.lua
                 vibe_bin=$<TARGET_FILE:vibe>)
set_tests_properties(fixit_cases PROPERTIES WORKING_DIRECTORY
                                            ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME code_layout_cases COMMAND $<TARGET_FILE:vibe> cast --spell
                                        tests/code_layout_cases.lua)
set_tests_properties(code_layout_cases PROPERTIES WORKING_DIRECTORY
                                                  ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME doc_style_cases COMMAND $<TARGET_FILE:vibe> cast --spell
                                      tests/doc_style_cases.lua)
set_tests_properties(doc_style_cases PROPERTIES WORKING_DIRECTORY
                                                ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME magic_literals_cases COMMAND $<TARGET_FILE:vibe> cast --spell
                                           tests/magic_literals_cases.lua)
set_tests_properties(magic_literals_cases
                     PROPERTIES WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME raw_concurrency_cases COMMAND $<TARGET_FILE:vibe> cast --spell
                                            tests/raw_concurrency_cases.lua)
set_tests_properties(raw_concurrency_cases
                     PROPERTIES WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME schema_coverage_cases COMMAND $<TARGET_FILE:vibe> cast --spell
                                            tests/schema_coverage_cases.lua)
set_tests_properties(schema_coverage_cases
                     PROPERTIES WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME optional_access_cases COMMAND $<TARGET_FILE:vibe> cast --spell
                                            tests/optional_access_cases.lua)
set_tests_properties(optional_access_cases
                     PROPERTIES WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME use_after_move_cases COMMAND $<TARGET_FILE:vibe> cast --spell
                                           tests/use_after_move_cases.lua)
set_tests_properties(use_after_move_cases
                     PROPERTIES WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME parallel_cases COMMAND $<TARGET_FILE:vibe> cast --spell
                                     tests/parallel_cases.lua)
set_tests_properties(parallel_cases PROPERTIES WORKING_DIRECTORY
                                               ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME lint_runner_cases COMMAND $<TARGET_FILE:vibe> cast --spell
                                        tests/lint_runner_cases.lua)
set_tests_properties(lint_runner_cases PROPERTIES WORKING_DIRECTORY
                                                  ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME clean_files_cases COMMAND $<TARGET_FILE:vibe> cast --spell
                                        tests/clean_files_cases.lua)
set_tests_properties(clean_files_cases PROPERTIES WORKING_DIRECTORY
                                                  ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME explicit_presence_cases COMMAND $<TARGET_FILE:vibe> cast --spell
                                              tests/explicit_presence_cases.lua)
set_tests_properties(explicit_presence_cases
                     PROPERTIES WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME project_api_cases COMMAND $<TARGET_FILE:vibe> cast --spell
                                        tests/project_api_cases.lua)
add_test(NAME spell_helpers_cases COMMAND $<TARGET_FILE:vibe> cast --spell
                                          tests/spell_helpers_cases.lua)
set_tests_properties(project_api_cases spell_helpers_cases
                     PROPERTIES WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
# VIBE_PROFILE is read once per process, so the stage report needs its own run.
add_test(NAME profile_report COMMAND $<TARGET_FILE:vibe> cast lint checks=doc
                                     paths=samples/testproject)
set_tests_properties(
  profile_report
  PROPERTIES
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} ENVIRONMENT VIBE_PROFILE=1
    PASS_REGULAR_EXPRESSION
    "Profile: vibe\\.project.*documentation resolution +[0-9.]+s +1 calls")

# The terminal interface spells also run without a terminal: snapshots and
# queries print text.
add_test(NAME project_browser_snapshot
         COMMAND $<TARGET_FILE:vibe> cast project-browser
                 paths=samples/testproject snapshot=110x20 tab=classes)
add_test(NAME symbol_browser_query
         COMMAND $<TARGET_FILE:vibe> cast symbol-browser
                 paths=samples/testproject query=Counter)
add_test(
  NAME change_impact_identity
  COMMAND
    $<TARGET_FILE:vibe> cast change-impact paths=samples/testproject
    "symbols=::sample::flow::checkedApply(18, ::sample::Counter&3, int),::missing"
)
set_tests_properties(project_browser_snapshot symbol_browser_query
                     PROPERTIES WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
set_tests_properties(
  change_impact_identity
  PROPERTIES WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
             PASS_REGULAR_EXPRESSION "Found 4 direct impacts")
set_tests_properties(project_browser_snapshot PROPERTIES PASS_REGULAR_EXPRESSION
                                                         "2 Classes.*Counter")
set_tests_properties(symbol_browser_query PROPERTIES PASS_REGULAR_EXPRESSION
                                                     "::sample::Counter\tclass")
add_test(
  NAME html_doc_routes
  COMMAND
    $<TARGET_FILE:vibe> cast html-doc
    paths=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/html_routes/src
    root=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/html_routes
    output=${CMAKE_CURRENT_BINARY_DIR}/html_doc_route_site)
set_tests_properties(
  html_doc_routes PROPERTIES WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
                             FIXTURES_SETUP html_site)

# Check the generated outputs, not only that their spells succeed.
find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
  add_test(
    NAME spell_input_cases
    COMMAND ${Python3_EXECUTABLE} -I tests/spell_input_cases.py
            $<TARGET_FILE:vibe>
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
  add_test(
    NAME json_report_cases
    COMMAND ${Python3_EXECUTABLE} -I tests/json_report_cases.py
            $<TARGET_FILE:vibe>
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
  add_test(
    NAME relics_command_cases
    COMMAND ${Python3_EXECUTABLE} -I tests/relics_command_cases.py
            $<TARGET_FILE:vibe>
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
  add_test(
    NAME lsp_cases
    COMMAND ${Python3_EXECUTABLE} -I tests/lsp_cases.py $<TARGET_FILE:vibe>
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
  add_test(
    NAME html_doc_links
    COMMAND
      ${Python3_EXECUTABLE} -I tools/check_html_site.py
      ${CMAKE_CURRENT_BINARY_DIR}/html_doc_route_site --expect-call-contexts
      --expect-inheritance-details --expect-constructor-links
      --expect-usage-details --expect-test-callers
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
  set_tests_properties(html_doc_links PROPERTIES FIXTURES_REQUIRED html_site)

  add_test(
    NAME llm_doc_bundle
    COMMAND
      $<TARGET_FILE:vibe> cast llm-doc paths=src:tests root_namespace=::vibe
      output=${CMAKE_CURRENT_BINARY_DIR}/llm_doc_bundle)
  add_test(
    NAME llm_doc_catalog
    COMMAND ${Python3_EXECUTABLE} -I tools/check_llm_context.py
            ${CMAKE_CURRENT_BINARY_DIR}/llm_doc_bundle
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
  set_tests_properties(
    llm_doc_bundle PROPERTIES WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
                              FIXTURES_SETUP llm_bundle)
  set_tests_properties(llm_doc_catalog PROPERTIES FIXTURES_REQUIRED llm_bundle)
endif()

include(Fuzzing)
include(Coverage)
include(Mutation)

# Keep the scans of tests out of the user's cache. A second test run uses the
# relics of the first one.
get_property(
  VIBE_TESTS
  DIRECTORY
  PROPERTY TESTS)
set_property(
  TEST ${VIBE_TESTS}
  APPEND
  PROPERTY ENVIRONMENT_MODIFICATION
           "VIBE_RELIC_DIR=set:${CMAKE_BINARY_DIR}/relics")

# Configure test environment for sanitizers
if(ENABLE_ASAN
   OR ENABLE_UBSAN
   OR ENABLE_TSAN)
  find_program(LLVM_SYMBOLIZER llvm-symbolizer)
endif()

if(ENABLE_ASAN)
  # Create ASan suppressions file
  file(
    WRITE "${CMAKE_BINARY_DIR}/asan-suppressions.txt"
    "# MacOS specific
leak:libobjc.A.dylib

# Suppress exception-related leaks
leak:dlopen
leak:__cxa_throw
leak:std::runtime_error::~runtime_error
leak:__cxa_end_catch
leak:__cxa_get_globals

# Suppress Lua-related leaks
leak:lua
leak:liblua
")
  if(NOT LLVM_SYMBOLIZER)
    message(FATAL_ERROR "No llvm-symbolizer found")
  endif()

  set_tests_properties(
    vibe_tests
    PROPERTIES
      ENVIRONMENT
      "ASAN_OPTIONS=detect_leaks=1:symbolize=1:fast_unwind_on_malloc=1:detect_stack_use_after_return=1:detect_container_overflow=0:check_initialization_order=1:strict_init_order=1:abort_on_error=1:detect_odr_violation=1:allocator_may_return_null=1;ASAN_SYMBOLIZER_PATH=${LLVM_SYMBOLIZER};LSAN_OPTIONS=suppressions=${CMAKE_BINARY_DIR}/asan-suppressions.txt"
  )
elseif(ENABLE_UBSAN)
  set_tests_properties(
    vibe_tests
    PROPERTIES
      ENVIRONMENT
      "UBSAN_OPTIONS=print_stacktrace=1:symbolize=1:halt_on_error=1:abort_on_error=1;UBSAN_SYMBOLIZER_PATH=${LLVM_SYMBOLIZER}"
  )
elseif(ENABLE_TSAN)
  set_tests_properties(
    vibe_tests
    PROPERTIES
      ENVIRONMENT
      "TSAN_OPTIONS=second_deadlock_stack=1:halt_on_error=1:abort_on_error=1:symbolize=1:history_size=7;TSAN_SYMBOLIZER_PATH=${LLVM_SYMBOLIZER}"
  )
endif()

set(COMPILER_FLAGS
    -Wall
    -Wcast-align
    -Wdouble-promotion
    -Wextra
    -Werror
    -Wformat=2
    -Wimplicit-fallthrough
    -Wmisleading-indentation
    -Wno-narrowing
    -Wno-deprecated-declarations
    -Wno-dangling-else
    -Wno-unused-but-set-variable
    -Wnon-virtual-dtor
    -Wnull-dereference
    -Wold-style-cast
    -pedantic
    -Wpedantic
    -Wunused
    -Wno-missing-field-initializers # designated initializers rely on defaults
    -Wno-error=empty-body # needed for stdexec on gcc
)

if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  # Tolerate GCC-only warning flags.
  list(APPEND COMPILER_FLAGS -Wno-unknown-warning-option)
endif()

target_compile_options(vibe_options INTERFACE ${COMPILER_FLAGS})
