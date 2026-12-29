add_library(psprecomp_lib STATIC
  src/disassembler.cpp
  src/emitter.cpp)
target_include_directories(psprecomp_lib PUBLIC include)
target_link_libraries(psprecomp_lib PUBLIC dragon_common dragon_mips psp_runtime)
target_link_libraries(psprecomp_lib PRIVATE dragon_warnings)

add_executable(psprecomp src/main.cpp)
target_link_libraries(psprecomp PRIVATE psprecomp_lib dragon_warnings)

if(DRAGON_BUILD_TESTS)
  add_executable(psp_recomp_unit_tests tests/recomp_unit_tests.cpp)
  target_link_libraries(psp_recomp_unit_tests PRIVATE psprecomp_lib dragon_warnings)
  add_test(NAME psp_recomp_unit_tests COMMAND psp_recomp_unit_tests)

  # psp_runtime links ZLIB::ZLIB when zlib is available, so the generated-C99
  # DLL needs the same archive; find_package again because ZLIB_FOUND is set in
  # psp/runtime's directory scope, not here.
  find_package(ZLIB QUIET)
  set(DRAGON_PSP_DIFF_TEST_ZLIB "")
  if(ZLIB_FOUND)
    set(DRAGON_PSP_DIFF_TEST_ZLIB "$<TARGET_FILE:ZLIB::ZLIB>")
  endif()

  add_executable(psp_recomp_diff_tests tests/recomp_diff_tests.cpp)
  set_target_properties(psp_recomp_diff_tests PROPERTIES ENABLE_EXPORTS ON)
  target_link_libraries(psp_recomp_diff_tests PRIVATE psprecomp_lib ${CMAKE_DL_LIBS} dragon_warnings)
  target_compile_definitions(psp_recomp_diff_tests PRIVATE
    DRAGON_C_COMPILER="${CMAKE_C_COMPILER}"
    DRAGON_RUNTIME_INCLUDE_DIR="${CMAKE_SOURCE_DIR}/psp/runtime/include"
    DRAGON_BINARY_DIR="${CMAKE_BINARY_DIR}"
    # On Windows, linking the generated-C99 DLL also needs the static libs
    # psp_runtime itself depends on (dragon_mips for decode_mips(),
    # dragon_gpu3d for SoftGpu3d) -- a MinGW DLL, unlike an ELF .so, refuses
    # to link with any undefined symbol, even one only resolved later via
    # dlopen. $<TARGET_FILE:...> resolves the actual archive path/name
    # instead of hardcoding one.
    DRAGON_LIB_PSP_RUNTIME="$<TARGET_FILE:psp_runtime>"
    DRAGON_LIB_DRAGON_MIPS="$<TARGET_FILE:dragon_mips>"
    DRAGON_LIB_DRAGON_GPU3D="$<TARGET_FILE:dragon_gpu3d>"
    DRAGON_LIB_DRAGON_COMMON="$<TARGET_FILE:dragon_common>"
    DRAGON_LIB_ZLIB="${DRAGON_PSP_DIFF_TEST_ZLIB}")
  add_test(NAME psp_recomp_diff_tests COMMAND psp_recomp_diff_tests)
endif()
