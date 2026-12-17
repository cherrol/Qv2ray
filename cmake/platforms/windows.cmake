find_package(OpenSSL REQUIRED)
target_link_libraries(qv2ray_baselib PRIVATE wininet wsock32 ws2_32 user32 Rasapi32 Iphlpapi OpenSSL::SSL OpenSSL::Crypto Dbghelp)

install(TARGETS qv2ray RUNTIME DESTINATION .)

if(NOT QV2RAY_EMBED_TRANSLATIONS)
    install(FILES ${QV2RAY_QM_FILES} DESTINATION lang)
endif()

install(DIRECTORY ${CMAKE_BINARY_DIR}/winqt/ DESTINATION .)

# vcpkg links its runtime DLLs dynamically. Ship those DLLs next to qv2ray.exe
# rather than relying on a developer's PATH; this also covers the plugin DLLs
# loaded by the executable. The protoc DLL is a build-time compiler tool.
if(EXISTS "${QV2RAY_PLATFORM_LIBS_PREFIX}/bin")
    install(DIRECTORY "${QV2RAY_PLATFORM_LIBS_PREFIX}/bin/"
        DESTINATION .
        FILES_MATCHING
        PATTERN "*.dll"
        PATTERN "libprotoc.dll" EXCLUDE)
endif()

set(APPS "\${CMAKE_INSTALL_PREFIX}/qv2ray.exe")

include(cmake/deployment.cmake)

if(QV2RAY_AUTO_DEPLOY)
    set(QV2RAY_QtX_DIR ${Qt6_DIR})
    add_custom_command(TARGET qv2ray
        POST_BUILD
        COMMAND ${QV2RAY_QtX_DIR}/../../../bin/windeployqt ${CMAKE_BINARY_DIR}/qv2ray.exe --compiler-runtime --verbose 2 --dir ${CMAKE_BINARY_DIR}/winqt/)
endif()
