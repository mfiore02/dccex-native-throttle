cmake_minimum_required(VERSION 3.21)

project(dccex-native-throttle
  VERSION 0.1.0
  DESCRIPTION "Handheld throttle for DCC-EX: shared core and products"
  LANGUAGES CXX)

include(FetchContent)

# libdccex: the DCC-EX protocol library. For local development against a
# checkout, configure with -DFETCHCONTENT_SOURCE_DIR_LIBDCCEX=/path/to/libdccex.
FetchContent_Declare(libdccex
  GIT_REPOSITORY https://github.com/mfiore02/libdccex.git
  GIT_TAG        86b4ef8ec653108d52f8516b83d5de1cf5b5fae6)  # "Add encoder"
FetchContent_MakeAvailable(libdccex)

option(DNT_BUILD_TESTS "Build core tests and design-rule checks" ${PROJECT_IS_TOP_LEVEL})
option(DNT_WERROR "Treat warnings as errors in this project's targets" ${PROJECT_IS_TOP_LEVEL})

set(DNT_WARNINGS)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  set(DNT_WARNINGS -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion)
  if(DNT_WERROR)
    list(APPEND DNT_WARNINGS -Werror)
  endif()
endif()

if(DNT_BUILD_TESTS)
  enable_testing()
  FetchContent_Declare(doctest
    GIT_REPOSITORY https://github.com/doctest/doctest.git
    GIT_TAG        v2.5.3
    GIT_SHALLOW    TRUE)
  set(DOCTEST_NO_INSTALL ON CACHE BOOL "" FORCE)
  FetchContent_MakeAvailable(doctest)
  include(${doctest_SOURCE_DIR}/scripts/cmake/doctest.cmake)
endif()

add_subdirectory(core)
add_subdirectory(ui)

# The desktop CLI needs a POSIX terminal and sockets (Linux, macOS). It is
# on by default for host builds and off when cross-compiling for a board.
set(DNT_CLI_DEFAULT OFF)
if(UNIX AND NOT CMAKE_CROSSCOMPILING)
  set(DNT_CLI_DEFAULT ON)
endif()
option(DNT_BUILD_CLI "Build the desktop CLI (products/cli)" ${DNT_CLI_DEFAULT})
if(DNT_BUILD_CLI)
  if(NOT UNIX)
    message(FATAL_ERROR "DNT_BUILD_CLI needs a POSIX system (Linux or macOS)")
  endif()
  add_subdirectory(products/cli)
endif()
