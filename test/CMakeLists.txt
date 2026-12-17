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
endfunction()

ADD_QV2RAY_TEST(parse_ss_url src/core/connection/TestParseSS.cpp)
ADD_QV2RAY_TEST(parse_vmess_url src/core/connection/TestParseVmess.cpp)
ADD_QV2RAY_TEST(parse_vless_url src/core/connection/TestParseVLESS.cpp)
ADD_QV2RAY_TEST(parse_hysteria_url src/core/connection/TestParseHysteria.cpp)
ADD_QV2RAY_TEST(generation src/core/connection/TestGeneration.cpp)
ADD_QV2RAY_TEST(connection_view_state src/base/TestConnectionViewState.cpp)
ADD_QV2RAY_TEST(qjsonio libs/QJsonStruct/QJsonIO.cpp)
ADD_QV2RAY_TEST(realping src/components/latency/TestRealPing.cpp)
ADD_QV2RAY_TEST(direct_latency_support src/components/latency/TestDirectLatencySupport.cpp)
ADD_QV2RAY_TEST(proxy_latency_tester src/components/latency/TestProxyLatencyTester.cpp)
ADD_QV2RAY_TEST(startup_arguments src/base/TestStartupArguments.cpp)
ADD_QV2RAY_TEST(redaction src/core/settings/TestRedaction.cpp)
ADD_QV2RAY_TEST(subscription_crypto src/core/settings/TestSubscriptionCrypto.cpp)
ADD_QV2RAY_TEST(kernel_core src/core/kernel/TestKernelCore.cpp)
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
