# gbarecomp: Game Boy Advance ROM + game TOML -> C99 sources.
add_library(gbarecomp_lib STATIC
  src/disassembler.cpp
  src/emitter.cpp)
target_include_directories(gbarecomp_lib PUBLIC include)
target_link_libraries(gbarecomp_lib PUBLIC gba_runtime dragon_common PRIVATE dragon_warnings)

add_executable(gbarecomp src/main.cpp)
target_link_libraries(gbarecomp PRIVATE gbarecomp_lib dragon_warnings)

if(DRAGON_BUILD_TESTS)
  add_test(NAME gbarecomp_version COMMAND gbarecomp --version)

  add_executable(gba_recomp_unit_tests tests/recomp_unit_tests.cpp)
  target_compile_definitions(gba_recomp_unit_tests PRIVATE DRAGON_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
  target_link_libraries(gba_recomp_unit_tests PRIVATE gbarecomp_lib dragon_warnings)
  add_test(NAME gba_recomp_unit_tests COMMAND gba_recomp_unit_tests)

  add_executable(gba_recomp_diff_tests tests/recomp_diff_tests.cpp)
  set_target_properties(gba_recomp_diff_tests PROPERTIES ENABLE_EXPORTS ON)
  target_link_libraries(gba_recomp_diff_tests PRIVATE gbarecomp_lib ${CMAKE_DL_LIBS} dragon_warnings)
  target_compile_definitions(gba_recomp_diff_tests PRIVATE
    DRAGON_C_COMPILER="${CMAKE_C_COMPILER}"
    DRAGON_RUNTIME_INCLUDE_DIR="${CMAKE_SOURCE_DIR}/gba/runtime/include"
    DRAGON_BINARY_DIR="${CMAKE_BINARY_DIR}"
    DRAGON_LIB_RUNTIME="$<TARGET_FILE:gba_runtime>"
    DRAGON_LIB_COMMON="$<TARGET_FILE:dragon_common>")
  add_test(NAME gba_recomp_diff_tests COMMAND gba_recomp_diff_tests)
endif()
