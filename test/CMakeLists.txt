function(ADD_QV2RAY_TEST TEST_NAME TEST_SOURCE)
    add_executable(${TEST_NAME} ${TEST_SOURCE} catch.hpp)
    target_include_directories(${TEST_NAME}
        PRIVATE
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
        )
    target_link_libraries(
        ${TEST_NAME}
        PRIVATE
        $<$<TARGET_EXISTS:qv2ray_baselib>:qv2ray_baselib>
        )

    add_test(NAME QV2RAY_TEST_${TEST_NAME} COMMAND $<TARGET_FILE:${TEST_NAME}>)

    if(WIN32)
        # Tests link against the shared Qt runtime without running windeployqt.
        # Supply it here so running CTest from a clean developer shell never
        # reaches the Windows loader without Qt6Core.dll (which pops up one
        # system error dialog per failed test process).
        set(QV2RAY_TEST_TEMP_DIR "${CMAKE_BINARY_DIR}/test-tmp/${TEST_NAME}")
        file(MAKE_DIRECTORY "${QV2RAY_TEST_TEMP_DIR}")
        set_tests_properties(QV2RAY_TEST_${TEST_NAME} PROPERTIES
            ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>;TEMP=set:${QV2RAY_TEST_TEMP_DIR};TMP=set:${QV2RAY_TEST_TEMP_DIR}"
        )
    endif()
endfunction()

ADD_QV2RAY_TEST(parse_ss_url src/core/connection/TestParseSS.cpp)
ADD_QV2RAY_TEST(parse_vmess_url src/core/connection/TestParseVmess.cpp)
ADD_QV2RAY_TEST(parse_vless_url src/core/connection/TestParseVLESS.cpp)
ADD_QV2RAY_TEST(parse_hysteria_url src/core/connection/TestParseHysteria.cpp)
ADD_QV2RAY_TEST(generation src/core/connection/TestGeneration.cpp)
ADD_QV2RAY_TEST(connection_view_state src/base/TestConnectionViewState.cpp)
ADD_QV2RAY_TEST(qjsonstruct_compat src/base/TestQJsonStructCompat.cpp)
ADD_QV2RAY_TEST(qjsonio libs/QJsonStruct/QJsonIO.cpp)
ADD_QV2RAY_TEST(realping src/components/latency/TestRealPing.cpp)
ADD_QV2RAY_TEST(direct_latency_support src/components/latency/TestDirectLatencySupport.cpp)
ADD_QV2RAY_TEST(proxy_latency_tester src/components/latency/TestProxyLatencyTester.cpp)
ADD_QV2RAY_TEST(startup_arguments src/base/TestStartupArguments.cpp)
ADD_QV2RAY_TEST(redaction src/core/settings/TestRedaction.cpp)
ADD_QV2RAY_TEST(subscription_crypto src/core/settings/TestSubscriptionCrypto.cpp)
ADD_QV2RAY_TEST(clash_subscription src/core/connection/TestClashSubscription.cpp)
target_sources(clash_subscription PRIVATE
    ${CMAKE_SOURCE_DIR}/src/plugins/subscription-adapters/core/ClashSubscriptionDecoder.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/subscription-adapters/core/SubscriptionAdapter.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/protocols/core/OutboundHandler.cpp
    )
target_include_directories(clash_subscription PRIVATE
    ${CMAKE_SOURCE_DIR}/src/plugin-interface
    ${CMAKE_SOURCE_DIR}/src/plugins/subscription-adapters/core
    ${CMAKE_SOURCE_DIR}/src/plugins/common
    ${CMAKE_SOURCE_DIR}/src/plugins/protocols/core
    ${CMAKE_SOURCE_DIR}/src
    )
target_link_libraries(clash_subscription PRIVATE yaml-cpp::yaml-cpp)
ADD_QV2RAY_TEST(kernel_core src/core/kernel/TestKernelCore.cpp)
ADD_QV2RAY_TEST(semver src/components/update/TestSemver.cpp)
ADD_QV2RAY_TEST(qrcode src/ui/TestQRCode.cpp)
target_include_directories(qrcode PRIVATE ${CMAKE_SOURCE_DIR}/3rdparty/qt-qrcode/lib)
target_link_libraries(qrcode PRIVATE qv2ray_qrencode)
if(QV2RAY_DEFAULT_VCORE_PATH AND NOT QV2RAY_DEFAULT_VCORE_PATH STREQUAL "unset")
    target_compile_definitions(kernel_core PRIVATE QV2RAY_TEST_DEFAULT_CORE_PATH_OVERRIDDEN)
endif()
if(QV2RAY_DEFAULT_CORE_TYPE AND NOT QV2RAY_DEFAULT_CORE_TYPE STREQUAL "auto" AND NOT QV2RAY_DEFAULT_CORE_TYPE STREQUAL "unset")
    target_compile_definitions(kernel_core PRIVATE QV2RAY_TEST_DEFAULT_CORE_TYPE="${QV2RAY_DEFAULT_CORE_TYPE}")
endif()
if(UNIX)
    ADD_QV2RAY_TEST(kernel_validation src/core/kernel/TestKernelValidation.cpp)
    ADD_QV2RAY_TEST(icmp_sequence src/components/latency/TestIcmpSequence.cpp)
endif()
