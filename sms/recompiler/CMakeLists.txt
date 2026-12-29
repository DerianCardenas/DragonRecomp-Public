# smsrecomp: Sega Master System / Game Gear ROM + game TOML -> C99 sources.
add_library(smsrecomp_lib STATIC
  src/disassembler.cpp
  src/emitter.cpp)
target_include_directories(smsrecomp_lib PUBLIC include)
target_link_libraries(smsrecomp_lib PUBLIC sms_runtime dragon_common PRIVATE dragon_warnings)

add_executable(smsrecomp src/main.cpp)
target_link_libraries(smsrecomp PRIVATE smsrecomp_lib dragon_warnings)

if(DRAGON_BUILD_TESTS)
  add_test(NAME smsrecomp_version COMMAND smsrecomp --version)

  add_executable(sms_recomp_diff_tests tests/recomp_diff_tests.cpp)
  set_target_properties(sms_recomp_diff_tests PROPERTIES ENABLE_EXPORTS ON)
  target_link_libraries(sms_recomp_diff_tests PRIVATE smsrecomp_lib ${CMAKE_DL_LIBS} dragon_warnings)
  target_compile_definitions(sms_recomp_diff_tests PRIVATE
    DRAGON_C_COMPILER="${CMAKE_C_COMPILER}"
    DRAGON_RUNTIME_INCLUDE_DIR="${CMAKE_SOURCE_DIR}/sms/runtime/include"
    DRAGON_BINARY_DIR="${CMAKE_BINARY_DIR}"
    DRAGON_LIB_RUNTIME="$<TARGET_FILE:sms_runtime>"
    DRAGON_LIB_COMMON="$<TARGET_FILE:dragon_common>")
  add_test(NAME sms_recomp_diff_tests COMMAND sms_recomp_diff_tests)

  add_executable(sms_recomp_unit_tests tests/recomp_unit_tests.cpp)
  target_link_libraries(sms_recomp_unit_tests PRIVATE smsrecomp_lib dragon_warnings)
  add_test(NAME sms_recomp_unit_tests COMMAND sms_recomp_unit_tests)
endif()
