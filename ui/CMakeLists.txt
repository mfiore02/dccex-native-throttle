# How the display looks: the core's View drawn into a 128 x 64 framebuffer.
# Shared by every product, so the CLI shows exactly what the OLED will.

set(DNT_UI_SOURCES
  src/draw.cpp
  src/font.cpp
  src/screen.cpp)

add_library(dnt_ui STATIC ${DNT_UI_SOURCES})
add_library(dnt::ui ALIAS dnt_ui)
target_include_directories(dnt_ui PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_link_libraries(dnt_ui PUBLIC dnt::core)
target_compile_options(dnt_ui PRIVATE ${DNT_WARNINGS})

if(DNT_BUILD_TESTS)
  add_executable(dnt_ui_tests
    tests/main.cpp
    tests/draw_test.cpp
    tests/screen_test.cpp)
  target_link_libraries(dnt_ui_tests PRIVATE dnt::ui doctest::doctest)
  target_compile_options(dnt_ui_tests PRIVATE ${DNT_WARNINGS})
  target_compile_definitions(dnt_ui_tests PRIVATE
    DNT_UI_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/golden")
  doctest_discover_tests(dnt_ui_tests TEST_PREFIX "ui: ")

  # Renders the screens the tests check, as images to look at.
  add_executable(dnt_ui_snapshots tools/snapshots.cpp)
  target_link_libraries(dnt_ui_snapshots PRIVATE dnt::ui)
  target_include_directories(dnt_ui_snapshots PRIVATE tests)
  target_compile_options(dnt_ui_snapshots PRIVATE ${DNT_WARNINGS})

  # Design rule: only freestanding standard headers.
  add_test(NAME ui.check.include_allowlist
    COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_CURRENT_SOURCE_DIR}
            -P ${PROJECT_SOURCE_DIR}/cmake/CheckIncludes.cmake)

  # Design rules: freestanding, no exceptions, no RTTI, no allocation.
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_library(dnt_ui_freestanding_check OBJECT
      checks/freestanding_check.cpp ${DNT_UI_SOURCES})
    target_include_directories(dnt_ui_freestanding_check PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}/include ${PROJECT_SOURCE_DIR}/core/include
      ${libdccex_SOURCE_DIR}/include)
    target_compile_features(dnt_ui_freestanding_check PRIVATE cxx_std_17)
    target_compile_definitions(dnt_ui_freestanding_check PRIVATE DNT_MAX_UNITS=${DNT_MAX_UNITS})
    target_compile_options(dnt_ui_freestanding_check PRIVATE
      ${DNT_WARNINGS} -ffreestanding -fno-exceptions -fno-rtti)

    add_test(NAME ui.check.no_allocation
      COMMAND ${CMAKE_COMMAND} -DNM=${CMAKE_NM}
              "-DOBJECTS=$<TARGET_OBJECTS:dnt_ui_freestanding_check>"
              -P ${PROJECT_SOURCE_DIR}/cmake/CheckNoAlloc.cmake)
  endif()
endif()
