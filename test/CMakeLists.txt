function(ADD_qxray_TEST TEST_NAME TEST_SOURCE)
    add_executable(${TEST_NAME} ${TEST_SOURCE} catch.hpp)
    target_include_directories(${TEST_NAME}
        PRIVATE
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
        )
    target_link_libraries(
        ${TEST_NAME}
        PRIVATE
        $<$<TARGET_EXISTS:qxray_baselib>:qxray_baselib>
        )

    add_test(NAME qxray_TEST_${TEST_NAME} COMMAND $<TARGET_FILE:${TEST_NAME}>)

    if(WIN32)
        # Tests link against the shared Qt runtime without running windeployqt.
        # Supply it here so running CTest from a clean developer shell never
        # reaches the Windows loader without Qt6Core.dll (which pops up one
        # system error dialog per failed test process).
        set(qxray_TEST_TEMP_DIR "${CMAKE_BINARY_DIR}/test-tmp/${TEST_NAME}")
        file(MAKE_DIRECTORY "${qxray_TEST_TEMP_DIR}")
        set_tests_properties(qxray_TEST_${TEST_NAME} PROPERTIES
            ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>;TEMP=set:${qxray_TEST_TEMP_DIR};TMP=set:${qxray_TEST_TEMP_DIR}"
        )
    endif()
endfunction()

ADD_qxray_TEST(parse_ss_url src/core/connection/TestParseSS.cpp)
ADD_qxray_TEST(parse_vmess_url src/core/connection/TestParseVmess.cpp)
ADD_qxray_TEST(parse_vless_url src/core/connection/TestParseVLESS.cpp)
ADD_qxray_TEST(parse_hysteria_url src/core/connection/TestParseHysteria.cpp)
ADD_qxray_TEST(generation src/core/connection/TestGeneration.cpp)
ADD_qxray_TEST(connection_validation src/base/TestConnectionValidation.cpp)
ADD_qxray_TEST(connection_view_state src/base/TestConnectionViewState.cpp)
if(qxray_USE_QWIDGET)
    ADD_qxray_TEST(connection_list src/ui/TestConnectionList.cpp)
    target_sources(connection_list PRIVATE
        ${CMAKE_SOURCE_DIR}/src/ui/common/QvMessageBus.hpp
        ${CMAKE_SOURCE_DIR}/src/ui/widgets/models/ConnectionModelHelper.cpp
        ${CMAKE_SOURCE_DIR}/src/ui/widgets/widgets/ConnectionItemWidget.cpp
        ${CMAKE_SOURCE_DIR}/src/ui/widgets/widgets/ConnectionItemWidget.ui
        ${CMAKE_SOURCE_DIR}/src/ui/widgets/styles/PineJadeTheme.cpp)
    set_tests_properties(qxray_TEST_connection_list PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
ADD_qxray_TEST(qjsonstruct_compat src/base/TestQJsonStructCompat.cpp)
ADD_qxray_TEST(qjsonio libs/QJsonStruct/QJsonIO.cpp)
ADD_qxray_TEST(realping src/components/latency/TestRealPing.cpp)
ADD_qxray_TEST(direct_latency_support src/components/latency/TestDirectLatencySupport.cpp)
ADD_qxray_TEST(proxy_latency_tester src/components/latency/TestProxyLatencyTester.cpp)
ADD_qxray_TEST(latency_report src/components/latency/TestLatencyReport.cpp)
ADD_qxray_TEST(startup_arguments src/base/TestStartupArguments.cpp)
ADD_qxray_TEST(redaction src/core/settings/TestRedaction.cpp)
ADD_qxray_TEST(settings_migration src/core/settings/TestSettingsMigration.cpp)
ADD_qxray_TEST(profile_store src/core/settings/TestProfileStore.cpp)
ADD_qxray_TEST(subscription_plan src/core/settings/TestSubscriptionPlan.cpp)
# Opt in explicitly. Timings are diagnostic, not assertions on shared CI runners.
add_executable(benchmark_profiles EXCLUDE_FROM_ALL src/core/settings/BenchmarkProfiles.cpp)
target_include_directories(benchmark_profiles PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(benchmark_profiles PRIVATE qxray_baselib)
ADD_qxray_TEST(subscription_crypto src/core/settings/TestSubscriptionCrypto.cpp)
ADD_qxray_TEST(clash_subscription src/core/connection/TestClashSubscription.cpp)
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
ADD_qxray_TEST(kernel_core src/core/kernel/TestKernelCore.cpp)
ADD_qxray_TEST(semver src/components/update/TestSemver.cpp)
ADD_qxray_TEST(port_detector src/components/port/TestPortDetector.cpp)
ADD_qxray_TEST(geosite_reader src/components/geosite/TestGeositeReader.cpp)
ADD_qxray_TEST(ntp_client src/components/ntp/TestNTPClient.cpp)
ADD_qxray_TEST(translator src/components/translations/TestTranslator.cpp)
ADD_qxray_TEST(update_checker src/components/update/TestUpdateChecker.cpp)
ADD_qxray_TEST(proxy_configurator src/components/proxy/TestProxyConfigurator.cpp)
ADD_qxray_TEST(qrcode src/ui/TestQRCode.cpp)
target_include_directories(qrcode PRIVATE ${CMAKE_SOURCE_DIR}/3rdparty/qt-qrcode/lib)
target_link_libraries(qrcode PRIVATE qxray_qrencode)
if(qxray_DEFAULT_VCORE_PATH AND NOT qxray_DEFAULT_VCORE_PATH STREQUAL "unset")
    target_compile_definitions(kernel_core PRIVATE qxray_TEST_DEFAULT_CORE_PATH_OVERRIDDEN)
endif()
if(qxray_DEFAULT_CORE_TYPE AND NOT qxray_DEFAULT_CORE_TYPE STREQUAL "auto" AND NOT qxray_DEFAULT_CORE_TYPE STREQUAL "unset")
    target_compile_definitions(kernel_core PRIVATE qxray_TEST_DEFAULT_CORE_TYPE="${qxray_DEFAULT_CORE_TYPE}")
endif()
ADD_qxray_TEST(kernel_validation src/core/kernel/TestKernelValidation.cpp)
if(UNIX)
    ADD_qxray_TEST(icmp_sequence src/components/latency/TestIcmpSequence.cpp)
endif()
