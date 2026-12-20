# Find the spdlog library
#
# This module defines: - spdlog::spdlog, the library target

find_path(
  SPDLOG_INCLUDE_DIR
  NAMES spdlog/spdlog.h
  PATH_SUFFIXES include REQUIRED)

find_library(SPDLOG_LIBRARY NAMES spdlog REQUIRED)

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(spdlog REQUIRED_VARS SPDLOG_LIBRARY
                                                       SPDLOG_INCLUDE_DIR)

if(spdlog_FOUND AND NOT TARGET spdlog::spdlog)
  # spdlog is built with std::format, so it needs no fmt library
  add_library(spdlog::spdlog UNKNOWN IMPORTED)
  set_target_properties(
    spdlog::spdlog
    PROPERTIES IMPORTED_LOCATION "${SPDLOG_LIBRARY}"
               INTERFACE_INCLUDE_DIRECTORIES "${SPDLOG_INCLUDE_DIR}"
               INTERFACE_COMPILE_DEFINITIONS "SPDLOG_USE_STD_FORMAT")
endif()

mark_as_advanced(SPDLOG_INCLUDE_DIR SPDLOG_LIBRARY)
