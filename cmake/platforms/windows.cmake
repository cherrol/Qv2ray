find_package(OpenSSL REQUIRED)
target_link_libraries(qxray_baselib PRIVATE wininet wsock32 ws2_32 user32 Rasapi32 Iphlpapi OpenSSL::SSL OpenSSL::Crypto Dbghelp)

install(TARGETS qxray RUNTIME DESTINATION .)

if(NOT qxray_EMBED_TRANSLATIONS)
    install(FILES ${qxray_QM_FILES} DESTINATION lang)
endif()

install(DIRECTORY ${CMAKE_BINARY_DIR}/winqt/ DESTINATION .)

# vcpkg links its runtime DLLs dynamically. Ship those DLLs next to qxray.exe
# rather than relying on a developer's PATH; this also covers the plugin DLLs
# loaded by the executable. The protoc DLL is a build-time compiler tool.
if(EXISTS "${qxray_PLATFORM_LIBS_PREFIX}/bin")
    install(DIRECTORY "${qxray_PLATFORM_LIBS_PREFIX}/bin/"
        DESTINATION .
        FILES_MATCHING
        PATTERN "*.dll"
        PATTERN "libprotoc.dll" EXCLUDE)
endif()

set(APPS "\${CMAKE_INSTALL_PREFIX}/qxray.exe")

include(cmake/deployment.cmake)

if(qxray_AUTO_DEPLOY)
    set(qxray_QtX_DIR ${Qt6_DIR})
    add_custom_command(TARGET qxray
        POST_BUILD
        COMMAND ${qxray_QtX_DIR}/../../../bin/windeployqt ${CMAKE_BINARY_DIR}/qxray.exe --compiler-runtime --verbose 2 --dir ${CMAKE_BINARY_DIR}/winqt/)
endif()
