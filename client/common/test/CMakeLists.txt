set(MODULE_NAME "TestClient")
set(MODULE_PREFIX "TEST_CLIENT")

set(${MODULE_PREFIX}_DRIVER ${MODULE_NAME}.c)

disable_warnings_for_directory(${CMAKE_CURRENT_BINARY_DIR})

set(${MODULE_PREFIX}_TESTS
    TestClientRdpFile.c
    TestClientChannels.c
    TestClientCmdLine.c
    TestClientCmdLineStatus.c
    TestClientAutoReconnect.c
    TestClientWindowInfoService.c
    TestClientStats.c
    TestClientMonitorScale.c
)
if(BUILD_TESTING_INTERNAL)
  list(APPEND ${MODULE_PREFIX}_TESTS TestClientTouch.c)
endif()
if(UNIX AND WITH_AAD)
  list(APPEND ${MODULE_PREFIX}_TESTS TestClientAadAuthHelper.c)
endif()

set(FUZZERS TestFuzzClientRdpFile.c)

create_test_sourcelist(${MODULE_PREFIX}_SRCS ${${MODULE_PREFIX}_DRIVER} ${${MODULE_PREFIX}_TESTS})

add_executable(${MODULE_NAME} ${${MODULE_PREFIX}_SRCS})
target_compile_definitions(${MODULE_NAME} PRIVATE TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")

set(${MODULE_PREFIX}_LIBS ${${MODULE_PREFIX}_LIBS} freerdp-client)

target_link_libraries(${MODULE_NAME} PRIVATE ${${MODULE_PREFIX}_LIBS})

include(AddFuzzerTest)
add_fuzzer_test("${FUZZERS}" "freerdp-client freerdp winpr")

set_target_properties(${MODULE_NAME} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${TESTING_OUTPUT_DIRECTORY}")

foreach(test ${${MODULE_PREFIX}_TESTS})
  get_filename_component(TestName ${test} NAME_WE)
  add_test(NAME ${TestName} COMMAND ${MODULE_NAME} ${TestName})
  if(TestName STREQUAL "TestClientAadAuthHelper")
    set_tests_properties(${TestName} PROPERTIES TIMEOUT 20)
  endif()
endforeach()

set_property(TARGET ${MODULE_NAME} PROPERTY FOLDER "FreeRDP/Client/Test")

if(UNIX AND WITH_AAD)
  add_test(NAME TestClientAadAuthHelperDeadline COMMAND ${MODULE_NAME} TestClientAadAuthHelper --deadline)
  set_tests_properties(TestClientAadAuthHelperDeadline PROPERTIES TIMEOUT 130)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CHANNEL_RAIL_CLIENT)
  add_executable(TestClientRailIpc TestClientRailIpc.c)
  target_link_libraries(TestClientRailIpc PRIVATE freerdp-client freerdp winpr)
  target_link_options(TestClientRailIpc PRIVATE "-Wl,--wrap=freerdp_get_state")
  set_target_properties(TestClientRailIpc PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${TESTING_OUTPUT_DIRECTORY}")
  add_test(NAME TestClientRailIpc COMMAND TestClientRailIpc)
  set_tests_properties(TestClientRailIpc PROPERTIES TIMEOUT 10)
endif()
