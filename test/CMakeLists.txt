add_subdirectory(${CMAKE_SOURCE_DIR}/3rdparty/Catch2 ${CMAKE_CURRENT_BINARY_DIR}/Catch2 EXCLUDE_FROM_ALL)
add_library(qv2ray_catch STATIC CatchRunner.cpp)
target_link_libraries(qv2ray_catch PUBLIC Catch2::Catch2)
target_include_directories(qv2ray_catch PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

function(add_qv2ray_test name)
    add_executable(${name} ${ARGN})
    target_link_libraries(${name} PRIVATE qv2ray_baselib qv2ray_catch)
    add_test(NAME QV2RAY_TEST_${name} COMMAND ${name})
    set_tests_properties(QV2RAY_TEST_${name} PROPERTIES LABELS unit)
endfunction()

add_qv2ray_test(unit_tests
    TestMain.cpp
    libs/QJsonStruct/QJsonIO.cpp
    src/components/latency/TestRealPing.cpp
    src/components/proxy/TestWindowsIntegrationSafety.cpp
    src/core/connection/TestConfigEditorPersistence.cpp
    src/core/connection/TestFinalMask.cpp
    src/core/connection/TestGeneration.cpp
    src/core/connection/TestHysteria2.cpp
    src/core/connection/TestParseSS.cpp
    src/core/connection/TestParseVLESS.cpp
    src/core/connection/TestParseVmess.cpp
    src/core/connection/TestRetiredShareLinkTransports.cpp
    src/core/connection/TestStreamTransportMapping.cpp
    src/core/connection/TestTlsPinPersistence.cpp
    src/core/connection/TestTlsPinRuntimeSafety.cpp
    src/core/connection/TestVLESSEncryption.cpp
    src/core/connection/TestVLESSOpaqueQuery.cpp
    src/core/connection/TestVLESSRepresentation.cpp
    src/core/connection/TestXHTTP.cpp
    src/core/connection/VLESSOutboundSerializerTestHelper.cpp
    src/core/handler/TestConnectionContextResolver.cpp
    src/core/handler/TestDataSafety.cpp
    src/core/handler/TestRoutingPersistence.cpp
    src/core/kernel/TestKernelPathResolver.cpp
    src/core/settings/TestSettingsCompatibility.cpp
    src/ui/widgets/windows/TestGroupManagerSafety.cpp
    src/utils/TestDiagnosticSafety.cpp)
target_include_directories(unit_tests PRIVATE
    ${CMAKE_SOURCE_DIR}/src/plugin-interface
    ${CMAKE_SOURCE_DIR}/src/plugins/common
    ${CMAKE_SOURCE_DIR}/src/plugins/protocols/core)

add_qv2ray_test(kernel_process_lifecycle src/core/kernel/TestKernelProcessLifecycle.cpp)
add_qv2ray_test(threading_hygiene src/core/kernel/TestThreadingHygiene.cpp)
add_qv2ray_test(http_request_safety src/utils/TestHTTPRequestHelper.cpp)

option(QV2RAY_BUILD_ROUTING_UI_SAFETY "Build the full routing UI safety regression target" OFF)
if(QV2RAY_BUILD_ROUTING_UI_SAFETY)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    add_qv2ray_test(routing_ui_safety
        src/ui/widgets/TestRoutingUiSafety.cpp
        src/ui/widgets/TestGroupsAndImport.cpp
        src/ui/widgets/TestConnectionUi.cpp)
    target_link_libraries(routing_ui_safety PRIVATE Qt6::Test qv2ray_ui)
    if(CMAKE_CONFIGURATION_TYPES)
        set(ui_autogen_include "${CMAKE_BINARY_DIR}/qv2ray_ui_autogen/include_$<CONFIG>")
    else()
        set(ui_autogen_include "${CMAKE_BINARY_DIR}/qv2ray_ui_autogen/include")
    endif()
    target_include_directories(routing_ui_safety PRIVATE "${ui_autogen_include}")
    add_dependencies(routing_ui_safety qv2ray_ui_autogen)
    set_tests_properties(QV2RAY_TEST_routing_ui_safety PROPERTIES TIMEOUT 60 LABELS ui)
    if(NOT WIN32)
        set_tests_properties(QV2RAY_TEST_routing_ui_safety PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    endif()
endif()
