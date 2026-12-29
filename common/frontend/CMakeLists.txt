# Shared SDL3 frontend pieces: gamepad handling and the in-game control configurator.
# The mapping logic and the overlay's state machine live in dragon_common, which stays
# SDL-free; only what actually talks to SDL is here.
find_package(SDL3 CONFIG QUIET)
if(NOT SDL3_FOUND)
  message(STATUS "dragon_frontend: SDL3 not found (shared frontend disabled)")
  return()
endif()

add_library(dragon_frontend STATIC
  src/gamepad.cpp
  src/host_input.cpp
  src/overlay.cpp
  src/sdl_host.cpp)
target_include_directories(dragon_frontend PUBLIC include)
target_link_libraries(dragon_frontend PUBLIC dragon_common SDL3::SDL3)
target_link_libraries(dragon_frontend PRIVATE dragon_warnings)
target_compile_definitions(dragon_frontend PUBLIC DRAGON_HAVE_DRAGON_FRONTEND=1)

if(DRAGON_BUILD_TESTS)
  add_executable(dragon_sdl_host_tests tests/sdl_host_tests.cpp)
  target_link_libraries(dragon_sdl_host_tests PRIVATE dragon_frontend dragon_warnings)
  add_test(NAME dragon_sdl_host_tests COMMAND dragon_sdl_host_tests)
endif()
