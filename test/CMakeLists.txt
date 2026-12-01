set(AF_STAGE_TEST_INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/../../stage/source")

add_executable(test_plc_serial test_plc_serial.cpp)
af_enable_test_asserts(test_plc_serial)
target_include_directories(test_plc_serial PRIVATE ${AF_STAGE_TEST_INCLUDES})
target_link_libraries(test_plc_serial PRIVATE af_stage)
add_test(NAME plc_serial COMMAND test_plc_serial)

add_executable(test_plc_stage test_plc_stage.cpp)
af_enable_test_asserts(test_plc_stage)
target_include_directories(test_plc_stage PRIVATE ${AF_STAGE_TEST_INCLUDES})
target_link_libraries(test_plc_stage PRIVATE af_stage)
add_test(NAME plc_stage COMMAND test_plc_stage)

add_executable(test_plc_pty test_plc_pty.cpp)
af_enable_test_asserts(test_plc_pty)
target_include_directories(test_plc_pty PRIVATE ${AF_STAGE_TEST_INCLUDES})
target_link_libraries(test_plc_pty PRIVATE af_stage)
# 平台适配：macOS/BSD 的 openpty() 在 libSystem/<util.h>，无需额外库；
# Linux(glibc < 2.34) 的 openpty() 在 libutil，新版 glibc 已并入 libc，找到才链。
# Windows 没有 pty，测试会自行跳过（可用 AF_PLC_TEST_PORT=COMx 做真实串口冒烟）。
if(UNIX AND NOT APPLE)
    find_library(AF_UTIL_LIBRARY util)
    if(AF_UTIL_LIBRARY)
        target_link_libraries(test_plc_pty PRIVATE ${AF_UTIL_LIBRARY})
    endif()
endif()
add_test(NAME plc_pty COMMAND test_plc_pty)
set_tests_properties(plc_pty PROPERTIES TIMEOUT 20)
