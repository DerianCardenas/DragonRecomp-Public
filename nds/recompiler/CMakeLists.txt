add_library(ndsrecomp_lib STATIC
  src/disassembler.cpp
  src/emitter.cpp)
target_include_directories(ndsrecomp_lib PUBLIC include)
target_link_libraries(ndsrecomp_lib PUBLIC dragon_common nds_runtime)
target_link_libraries(ndsrecomp_lib PRIVATE dragon_warnings)

add_executable(ndsrecomp src/main.cpp)
target_link_libraries(ndsrecomp PRIVATE ndsrecomp_lib dragon_warnings)

if(DRAGON_BUILD_TESTS)
  add_test(NAME ndsrecomp_version COMMAND ndsrecomp --version)

  add_executable(nds_recomp_unit_tests tests/recomp_unit_tests.cpp)
  target_link_libraries(nds_recomp_unit_tests PRIVATE ndsrecomp_lib dragon_warnings)
  add_test(NAME nds_recomp_unit_tests COMMAND nds_recomp_unit_tests)

  add_executable(nds_recomp_diff_tests tests/recomp_diff_tests.cpp)
  set_target_properties(nds_recomp_diff_tests PROPERTIES ENABLE_EXPORTS ON)
  target_link_libraries(nds_recomp_diff_tests PRIVATE ndsrecomp_lib ${CMAKE_DL_LIBS} dragon_warnings)
  target_compile_definitions(nds_recomp_diff_tests PRIVATE
    DRAGON_C_COMPILER="${CMAKE_C_COMPILER}"
    DRAGON_RUNTIME_INCLUDE_DIR="${CMAKE_SOURCE_DIR}/nds/runtime/include"
    DRAGON_BINARY_DIR="${CMAKE_BINARY_DIR}"
    # See psp/recompiler/CMakeLists.txt: a MinGW DLL needs every static lib
    # nds_runtime depends on (dragon_gpu3d, for SoftGpu3d) linked in too.
    DRAGON_LIB_NDS_RUNTIME="$<TARGET_FILE:nds_runtime>"
    DRAGON_LIB_DRAGON_GPU3D="$<TARGET_FILE:dragon_gpu3d>"
    DRAGON_LIB_DRAGON_COMMON="$<TARGET_FILE:dragon_common>")
  add_test(NAME nds_recomp_diff_tests COMMAND nds_recomp_diff_tests)
endif()
