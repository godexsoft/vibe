# Mull's clang plugin, as mull_build.bzl builds it.
cmake_minimum_required(VERSION 3.26)
project(mull_ir_frontend LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(IRM_DIR
    ""
    CACHE PATH "libirm source tree")
set(MULL_RUST_DIR
    ""
    CACHE PATH "Install prefix of mull's Rust build")

find_package(LLVM REQUIRED CONFIG)
find_package(Clang REQUIRED CONFIG)
find_package(ZLIB REQUIRED)
find_package(SQLite3 REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBGIT2 REQUIRED IMPORTED_TARGET libgit2)
find_package(Threads REQUIRED)
message(STATUS "Building mull-ir-frontend for LLVM ${LLVM_PACKAGE_VERSION}")

file(GLOB_RECURSE _irm_sources CONFIGURE_DEPENDS "${IRM_DIR}/lib/*.cpp")
file(GLOB_RECURSE _mull_sources CONFIGURE_DEPENDS
     "${CMAKE_SOURCE_DIR}/lib/*.cpp")

add_library(
  mull-ir-frontend MODULE
  ${CMAKE_SOURCE_DIR}/tools/mull-ir-frontend/mull-cxx-ir-frontend.cpp
  ${_mull_sources}
  ${_irm_sources}
  ${MULL_RUST_DIR}/share/mull-bridge/bridge.rs.cc
  ${MULL_RUST_DIR}/share/mull-bridge/src/cxx.cc)

target_include_directories(
  mull-ir-frontend PRIVATE ${CMAKE_SOURCE_DIR}/include ${IRM_DIR}/include
                           ${MULL_RUST_DIR}/include)
target_include_directories(mull-ir-frontend SYSTEM
                           PRIVATE ${LLVM_INCLUDE_DIRS} ${CLANG_INCLUDE_DIRS})
separate_arguments(_llvm_definitions NATIVE_COMMAND "${LLVM_DEFINITIONS}")
target_compile_definitions(mull-ir-frontend PRIVATE ${_llvm_definitions})

# Shared LLVM libraries, so the plugin uses the same copy as clang.
target_link_libraries(
  mull-ir-frontend
  PRIVATE LLVM
          clang-cpp
          ${MULL_RUST_DIR}/lib/libmull_cxx_bridge.a
          PkgConfig::LIBGIT2
          SQLite::SQLite3
          ZLIB::ZLIB
          Threads::Threads
          ${CMAKE_DL_LIBS})
if(APPLE)
  target_link_libraries(
    mull-ir-frontend PRIVATE iconv "-framework CoreFoundation"
                             "-framework Security")
endif()

set_target_properties(
  mull-ir-frontend
  PROPERTIES PREFIX ""
             SUFFIX ""
             OUTPUT_NAME "mull-ir-frontend-${LLVM_VERSION_MAJOR}")

install(TARGETS mull-ir-frontend LIBRARY DESTINATION lib)
