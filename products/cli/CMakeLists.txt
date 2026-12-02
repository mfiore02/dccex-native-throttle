# Desktop CLI product: POSIX terminal and sockets around the throttle core.

add_library(dnt_cli_lib STATIC
  src/commands.cpp
  src/display.cpp
  src/keys.cpp
  src/live.cpp
  src/status.cpp)
target_include_directories(dnt_cli_lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(dnt_cli_lib PUBLIC dnt::core dnt::ui)
target_compile_options(dnt_cli_lib PRIVATE ${DNT_WARNINGS})

add_executable(dnt-cli src/main.cpp)
target_link_libraries(dnt-cli PRIVATE dnt_cli_lib)
target_compile_options(dnt-cli PRIVATE ${DNT_WARNINGS})

if(DNT_BUILD_TESTS)
  add_executable(dnt_cli_tests
    tests/main.cpp
    tests/commands_test.cpp
    tests/display_test.cpp
    tests/keys_test.cpp
    tests/live_test.cpp
    tests/status_test.cpp)
  target_link_libraries(dnt_cli_tests PRIVATE dnt_cli_lib doctest::doctest)
  target_compile_options(dnt_cli_tests PRIVATE ${DNT_WARNINGS})
  doctest_discover_tests(dnt_cli_tests TEST_PREFIX "cli: ")
endif()

# End-to-end: a scripted session against tools/fake_station.py.
if(DNT_BUILD_TESTS)
  find_package(Python3 COMPONENTS Interpreter)
  if(Python3_Interpreter_FOUND)
    add_test(NAME cli.integration
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_integration.py
              $<TARGET_FILE:dnt-cli> ${PROJECT_SOURCE_DIR}/tools/fake_station.py)
  endif()
endif()
