add_library(psxrecomp_lib STATIC
  src/disassembler.cpp
  src/emitter.cpp)
target_include_directories(psxrecomp_lib PUBLIC include)
target_link_libraries(psxrecomp_lib PUBLIC dragon_common dragon_mips ps1_runtime)
target_link_libraries(psxrecomp_lib PRIVATE dragon_warnings)

add_executable(psxrecomp src/main.cpp)
target_link_libraries(psxrecomp PRIVATE psxrecomp_lib dragon_warnings)

if(DRAGON_BUILD_TESTS)
  add_executable(ps1_recomp_unit_tests tests/recomp_unit_tests.cpp)
  target_link_libraries(ps1_recomp_unit_tests PRIVATE psxrecomp_lib dragon_warnings)
  add_test(NAME ps1_recomp_unit_tests COMMAND ps1_recomp_unit_tests)

  add_executable(ps1_recomp_diff_tests tests/recomp_diff_tests.cpp)
  set_target_properties(ps1_recomp_diff_tests PROPERTIES ENABLE_EXPORTS ON)
  target_link_libraries(ps1_recomp_diff_tests PRIVATE psxrecomp_lib ${CMAKE_DL_LIBS} dragon_warnings)
  target_compile_definitions(ps1_recomp_diff_tests PRIVATE
    DRAGON_C_COMPILER="${CMAKE_C_COMPILER}"
    DRAGON_RUNTIME_INCLUDE_DIR="${CMAKE_SOURCE_DIR}/ps1/runtime/include"
    DRAGON_BINARY_DIR="${CMAKE_BINARY_DIR}"
    # See psp/recompiler/CMakeLists.txt: a MinGW DLL needs every static lib
    # ps1_runtime depends on (dragon_mips, for decode_mips()) linked in too.
    DRAGON_LIB_PS1_RUNTIME="$<TARGET_FILE:ps1_runtime>"
    DRAGON_LIB_DRAGON_MIPS="$<TARGET_FILE:dragon_mips>"
    DRAGON_LIB_DRAGON_COMMON="$<TARGET_FILE:dragon_common>")
  add_test(NAME ps1_recomp_diff_tests COMMAND ps1_recomp_diff_tests)
endif()
