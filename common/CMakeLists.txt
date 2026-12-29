# Shared C++ libs: logging, TOML config loading, file io, hashing, ROM lookup, subprocesses.
add_library(dragon_common STATIC
  src/log.cpp
  src/sha1.cpp
  src/file_io.cpp
  src/fallback.cpp
  src/report_writer.cpp
  src/config.cpp
  src/rom_locator.cpp
  src/input.cpp
  src/input_overlay.cpp
  src/input_sdl_abi.cpp
  src/process.cpp)
target_include_directories(dragon_common PUBLIC include)
target_include_directories(dragon_common SYSTEM PRIVATE
  ${CMAKE_SOURCE_DIR}/third_party/tomlplusplus)
target_link_libraries(dragon_common PRIVATE dragon_warnings)

# SDL3 is only used to static_assert that dragon/input.h's mirrored scancode and gamepad
# constants still match SDL's. The library itself stays SDL-free so the input mapping can
# be unit tested in a headless CI build without SDL installed.
find_package(SDL3 CONFIG QUIET)
if(SDL3_FOUND)
  target_compile_definitions(dragon_common PRIVATE DRAGON_HAVE_SDL3=1)
  target_link_libraries(dragon_common PRIVATE SDL3::Headers)
endif()
if(WIN32)
  target_link_libraries(dragon_common PUBLIC shell32)
endif()

if(DRAGON_BUILD_TESTS)
  add_executable(dragon_common_tests tests/common_tests.cpp)
  target_link_libraries(dragon_common_tests PRIVATE dragon_common dragon_warnings)
  target_include_directories(dragon_common_tests SYSTEM PRIVATE
    ${CMAKE_SOURCE_DIR}/third_party/tomlplusplus)
  add_test(NAME dragon_common_tests COMMAND dragon_common_tests
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
endif()

add_subdirectory(gpu3d)
add_subdirectory(mips)
