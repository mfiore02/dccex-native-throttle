# The throttle core: hardware-independent behavior shared by every product.

set(DNT_CORE_SOURCES
  src/throttle.cpp)

set(DNT_MAX_UNITS 10 CACHE STRING "Most locos in one consist (1 to 255)")

add_library(dnt_core STATIC ${DNT_CORE_SOURCES})
# Public: View's layout depends on it, so every user of the core must agree.
target_compile_definitions(dnt_core PUBLIC DNT_MAX_UNITS=${DNT_MAX_UNITS})
add_library(dnt::core ALIAS dnt_core)
target_include_directories(dnt_core PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_compile_features(dnt_core PUBLIC cxx_std_17)
target_link_libraries(dnt_core PUBLIC dccex::dccex)
target_compile_options(dnt_core PRIVATE ${DNT_WARNINGS})

if(DNT_BUILD_TESTS)
  add_executable(dnt_core_tests
    tests/main.cpp
    tests/throttle_test.cpp
    tests/functions_test.cpp
    tests/recent_test.cpp
    tests/programming_test.cpp)
  target_link_libraries(dnt_core_tests PRIVATE dnt::core doctest::doctest)
  target_compile_options(dnt_core_tests PRIVATE ${DNT_WARNINGS})
  doctest_discover_tests(dnt_core_tests)

  # Design rule: only freestanding standard headers in the core.
  add_test(NAME core.check.include_allowlist
    COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_CURRENT_SOURCE_DIR}
            -P ${PROJECT_SOURCE_DIR}/cmake/CheckIncludes.cmake)

  # Design rules: freestanding, no exceptions, no RTTI, no allocation.
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_library(dnt_core_freestanding_check OBJECT
      checks/freestanding_check.cpp ${DNT_CORE_SOURCES})
    target_include_directories(dnt_core_freestanding_check PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}/include ${libdccex_SOURCE_DIR}/include)
    target_compile_features(dnt_core_freestanding_check PRIVATE cxx_std_17)
    target_compile_definitions(dnt_core_freestanding_check PRIVATE DNT_MAX_UNITS=${DNT_MAX_UNITS})
    target_compile_options(dnt_core_freestanding_check PRIVATE
      ${DNT_WARNINGS} -ffreestanding -fno-exceptions -fno-rtti)

    add_test(NAME core.check.no_allocation
      COMMAND ${CMAKE_COMMAND} -DNM=${CMAKE_NM}
              "-DOBJECTS=$<TARGET_OBJECTS:dnt_core_freestanding_check>"
              -P ${PROJECT_SOURCE_DIR}/cmake/CheckNoAlloc.cmake)
  endif()
endif()
