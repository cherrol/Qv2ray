find_package(Iconv REQUIRED)
find_library(CARBON NAMES Carbon)
find_library(COCOA NAMES Cocoa)
find_library(SECURITY NAMES Security)
target_link_libraries(qxray_baselib PRIVATE "-framework SystemConfiguration" "-framework CoreFoundation" ${SECURITY})

target_link_libraries(qxray PUBLIC
    Iconv::Iconv
    ${CARBON}
    ${COCOA}
    ${SECURITY}
    )
target_include_directories(qxray PRIVATE
    ${Iconv_INCLUDE_DIR}
    )

set(MACOSX_ICON "${CMAKE_SOURCE_DIR}/assets/icons/qxray.icns")
set(MACOSX_PLIST "${CMAKE_SOURCE_DIR}/assets/MacOSXBundleInfo.plist.in")

set_source_files_properties(${qxray_QM_FILES}
    PROPERTIES
    MACOSX_PACKAGE_LOCATION Resources/lang
    )

target_sources(qxray PRIVATE
    ${MACOSX_ICON}
    )

set_target_properties(qxray
    PROPERTIES
    MACOSX_BUNDLE TRUE
    MACOSX_BUNDLE_INFO_PLIST ${MACOSX_PLIST}
    MACOSX_BUNDLE_BUNDLE_NAME "qxray"
    MACOSX_BUNDLE_BUNDLE_VERSION ${qxray_VERSION_STRING}
    MACOSX_BUNDLE_COPYRIGHT "Copyright (c) 2019-2021 qxray Development Group"
    MACOSX_BUNDLE_GUI_IDENTIFIER "com.github.qxray"
    MACOSX_BUNDLE_ICON_FILE "qxray.icns"
    MACOSX_BUNDLE_INFO_STRING "Created by qxray Workgroup"
    MACOSX_BUNDLE_LONG_VERSION_STRING ${qxray_VERSION_STRING}
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${qxray_VERSION_STRING}
    RESOURCE ${MACOSX_ICON}
    )

# Destination paths below are relative to ${CMAKE_INSTALL_PREFIX}
install(TARGETS qxray
    BUNDLE  DESTINATION .   COMPONENT Runtime
    RUNTIME DESTINATION bin COMPONENT Runtime
    )
set(APPS "\${CMAKE_INSTALL_PREFIX}/qxray.app")
include(cmake/deployment.cmake)

if(qxray_AUTO_DEPLOY)
    set(qxray_QtX_DIR ${Qt6_DIR})
    add_custom_command(TARGET qxray POST_BUILD COMMAND ${qxray_QtX_DIR}/../../../bin/macdeployqt ${CMAKE_BINARY_DIR}/qxray.app)
endif()
