cmake_minimum_required(VERSION 3.28)

file(STRINGS "${CMAKE_SOURCE_DIR}/makespec/VERSION" qxray_APP_VERSION)
file(STRINGS "${CMAKE_SOURCE_DIR}/makespec/BUILDVERSION" qxray_BUILD_VERSION)
file(STRINGS "${CMAKE_SOURCE_DIR}/makespec/VERSIONSUFFIX" qxray_VERSION_SUFFIX)

set(qxray_VERSION_STRING "${qxray_APP_VERSION}${qxray_VERSION_SUFFIX}")
project(qxray)

macro(QVLOG MSG)
    set(qxray_BUILD_STATS "${qxray_BUILD_STATS}${MSG}: ${${MSG}}\r\n")
endmacro()

set(VERSION_LIST ${qxray_APP_VERSION})
string(REPLACE "." ";" VERSION_LIST ${VERSION_LIST})
separate_arguments(VERSION_LIST)

list(GET VERSION_LIST 0 CMAKE_PROJECT_VERSION_MAJOR)
list(GET VERSION_LIST 1 CMAKE_PROJECT_VERSION_MINOR)
list(GET VERSION_LIST 2 CPACK_PACKAGE_VERSION_PATCH)

add_definitions(-Dqxray_VERSION_MAJOR=${CMAKE_PROJECT_VERSION_MAJOR})
add_definitions(-Dqxray_VERSION_MINOR=${CMAKE_PROJECT_VERSION_MINOR})
add_definitions(-Dqxray_VERSION_BUGFIX=${CPACK_PACKAGE_VERSION_PATCH})
add_definitions(-Dqxray_VERSION_BUILD=${qxray_BUILD_VERSION})
add_definitions(-Dqxray_VERSION_STRING="${qxray_VERSION_STRING}")

# Tweaks and other defaults
# Search for project modules in the source tree before the toolchain modules.
set(CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake" ${CMAKE_MODULE_PATH})

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(MSVC)
    set(CMAKE_CXX_EXTENSIONS OFF)
endif()

if(ANDROID)
    message("Android ABI: ${CMAKE_ANDROID_ARCH}")
    message("Android SDK: ${ANDROID_SDK}")
    include(cmake/platforms/android.cmake)
    include(cmake/platforms/prefixes.cmake)
endif()

option(USE_MINGW "Use MinGW on Windows" OFF)

if(WIN32)
    include(cmake/versioninfo/generate_product_version.cmake)
    generate_product_version(
        qxray_RC
        NAME               "qxray"
        BUNDLE             "qxray Project Family"
        ICON               "${CMAKE_SOURCE_DIR}/assets/icons/qxray.ico"
        VERSION_MAJOR      ${CMAKE_PROJECT_VERSION_MAJOR}
        VERSION_MINOR      ${CMAKE_PROJECT_VERSION_MINOR}
        VERSION_PATCH      ${CPACK_PACKAGE_VERSION_PATCH}
        VERSION_REVISION   ${qxray_BUILD_VERSION}
        COMPANY_NAME       "qxray Workgroup"
        COMPANY_COPYRIGHT  "qxray Workgroup 2021"
        FILE_DESCRIPTION   "qxray Main Application"
        )
    add_definitions(-DUNICODE -D_UNICODE -DNOMINMAX)
    set(GUI_TYPE WIN32)
    if(USE_MINGW)
        if(NOT DEFINED MinGW_ROOT)
            set(MinGW_ROOT "C:/msys64/mingw64")
        endif()
        set(qxray_PLATFORM_LIBS_BIN_PREFIX ${MinGW_ROOT}/bin)
        set(qxray_PLATFORM_LIBS_PREFIX ${MinGW_ROOT})
        set(qxray_PLATFORM_LIBS_NO_DEBUG_SUBDIR ON)
    else()
        add_compile_options("/utf-8")
        add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/std:c++17>")
        add_definitions(-D_WIN32_WINNT=0x0A00 -D_SCL_SECURE_NO_WARNINGS -D_CRT_SECURE_NO_WARNINGS)
        if(VCPKG_INSTALLED_DIR AND VCPKG_TARGET_TRIPLET)
            set(qxray_PLATFORM_LIBS_PREFIX "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}")
        elseif(CMAKE_CL_64)
            message(FATAL_ERROR "Windows x64 builds require vcpkg (VCPKG_INSTALLED_DIR/VCPKG_TARGET_TRIPLET), or a system dependency prefix configured explicitly.")
        else()
            message(FATAL_ERROR "32-bit Windows builds require a system dependency prefix configured explicitly.")
        endif()
    endif()
    include(cmake/platforms/prefixes.cmake)
endif()

message(" ")
message("qxray Version: ${qxray_VERSION_STRING}")
message("qxray Build Version: ${qxray_BUILD_VERSION}")
message("|-------------------------------------------------|")
message("| qxray, A Cross Platform Xray/V2Ray Qt Client.  |")
message("| Licenced under GPLv3                            |")
message("|                                                 |")
message("| You may only use this program to the extent     |")
message("| permitted by local law.                         |")
message("|                                                 |")
message("| See: https://www.gnu.org/licenses/gpl-3.0.html  |")
message("|-------------------------------------------------|")
message("| Project Homepage: https://github.com/qxray     |")
message("| Welcome to contribute!                          |")
message("|-------------------------------------------------|")
message(" ")

# ==================================================================================
# qxray compile arguments
# ==================================================================================
option(qxray_AUTO_DEPLOY "Automatically run deploy command after build" ON)
QVLOG(qxray_AUTO_DEPLOY)

option(BUILD_TESTING "Build Tests" OFF)
QVLOG(BUILD_TESTING)

set(qxray_DEFAULT_VASSETS_PATH "unset" CACHE STRING "Default core assets path")
QVLOG(qxray_DEFAULT_VASSETS_PATH)

set(qxray_DEFAULT_VCORE_PATH "unset" CACHE STRING "Default core executable path (Xray-core by default)")
QVLOG(qxray_DEFAULT_VCORE_PATH)

set(qxray_DEFAULT_CORE_TYPE "auto" CACHE STRING "Default core implementation for new configs: auto, xray, v2ray-v5")
QVLOG(qxray_DEFAULT_CORE_TYPE)

option(qxray_BUNDLED_CORES "Default new Linux configurations to the Xray core bundled with the portable package" OFF)
QVLOG(qxray_BUNDLED_CORES)

option(qxray_DISABLE_AUTO_UPDATE "Disable Update Checker" OFF)
QVLOG(qxray_DISABLE_AUTO_UPDATE)

option(qxray_HAS_BUILTIN_PLUGINS "Build with builtin plugins" ON)
QVLOG(qxray_HAS_BUILTIN_PLUGINS)

option(qxray_EMBED_TRANSLATIONS "Embed Translations" OFF)
option(qxray_HAS_SINGLEAPPLICATION "Build With SingleApplication" ON)

set(qxray_UI_TYPE "QWidget" CACHE STRING "qxray GUI Component")
QVLOG(qxray_UI_TYPE)

option(qxray_QT6 "Use Qt6 (requires Qt 6.8 or newer)" ON)

if(qxray_UI_TYPE STREQUAL "QWidget")
    set(qxray_USE_QWIDGET ON)
    set(qxray_USE_QML OFF)
elseif(qxray_UI_TYPE STREQUAL "QML")
    set(qxray_USE_QWIDGET OFF)
    set(qxray_USE_QML ON)
elseif(qxray_UI_TYPE STREQUAL "CLI")
    set(qxray_USE_QWIDGET OFF)
    set(qxray_USE_QML OFF)
else()
    message(FATAL_ERROR "The given qxray_UI_TYPE: ${qxray_UI_TYPE} is invalid, expected: QWidget, QML, CLI")
endif()

if(ANDROID)
    set(qxray_EMBED_TRANSLATIONS ON)
    set(qxray_USE_QML ON)
    set(qxray_USE_QWIDGET OFF)
    set(qxray_HAS_SINGLEAPPLICATION OFF)
    set(qxray_QT6 ON)
    message("-- Use Qt6 for Android build.")
endif()

QVLOG(qxray_EMBED_TRANSLATIONS)
QVLOG(qxray_USE_QML)
QVLOG(qxray_USE_QWIDGET)
QVLOG(qxray_HAS_SINGLEAPPLICATION)

if(qxray_HAS_SINGLEAPPLICATION)
    set(qxray_SINGLEAPPLICATION_PROVIDER "module" CACHE STRING "SingleApplication Provider")
    QVLOG(qxray_SINGLEAPPLICATION_PROVIDER)
endif()

if(qxray_USE_QML)
    set(qxray_QT6 ON)
    message("-- Use Qt6 for QML build.")
    option(qxray_QML_LIVE_UPDATE "Use QMLLive for live updated QML" OFF)
    # QMLLive opens an unauthenticated remote update channel. It must never be
    # enabled in release builds, even by mistake.
    if(qxray_QML_LIVE_UPDATE AND NOT "${CMAKE_BUILD_TYPE}" STREQUAL "Debug")
        message(WARNING "qxray_QML_LIVE_UPDATE is only allowed for Debug builds; disabling it.")
        set(qxray_QML_LIVE_UPDATE OFF)
    endif()
    QVLOG(qxray_QML_LIVE_UPDATE)
elseif(qxray_USE_QWIDGET)
    option(qxray_HAS_BUILTIN_THEMES "Build with built-in themes" ON)
    set(qxray_QNODEEDITOR_PROVIDER "module" CACHE STRING "QNodeEditor Provider")
    QVLOG(qxray_HAS_BUILTIN_THEMES)
    QVLOG(qxray_QNODEEDITOR_PROVIDER)
endif()

QVLOG(qxray_QT6)

if(qxray_QT6)
    cmake_policy(SET CMP0072 NEW)
    set(QV_QT_MAJOR_VERSION 6)
    set(QV_QT_MINOR_VERSION 8)
    set(QV_QT_LIBNAME Qt6)
    add_definitions(-Dqxray_QT6=1)
endif()

if(NOT qxray_QT6)
    message(FATAL_ERROR "QvPlugin-Interface v5 requires Qt6. Configure with -Dqxray_QT6=ON.")
endif()


# ==================================================================================
# Default Core/Assets Path
# ==================================================================================
if(qxray_DEFAULT_VCORE_PATH AND NOT qxray_DEFAULT_VCORE_PATH STREQUAL "unset")
    add_definitions(-Dqxray_DEFAULT_VCORE_PATH="${qxray_DEFAULT_VCORE_PATH}")
endif()
if(qxray_DEFAULT_VASSETS_PATH AND NOT qxray_DEFAULT_VASSETS_PATH STREQUAL "unset")
    add_definitions(-Dqxray_DEFAULT_VASSETS_PATH="${qxray_DEFAULT_VASSETS_PATH}")
endif()
if(qxray_DEFAULT_CORE_TYPE AND NOT qxray_DEFAULT_CORE_TYPE STREQUAL "unset")
    add_definitions(-Dqxray_DEFAULT_CORE_TYPE="${qxray_DEFAULT_CORE_TYPE}")
endif()
if(qxray_BUNDLED_CORES)
    add_definitions(-Dqxray_BUNDLED_CORES)
endif()

# ==================================================================================
# Embed Translations, Translation Search Path
# ==================================================================================
set(qxray_TRANSLATION_PATH "unset" CACHE STRING "qxray translations path (C++ expression)")
if(qxray_EMBED_TRANSLATIONS)
    add_definitions(-Dqxray_EMBED_TRANSLATIONS)
    configure_file(translations/translations.qrc ${CMAKE_BINARY_DIR} COPYONLY)
    set(qxray_EMBED_TRANSLATION_QRC ${CMAKE_BINARY_DIR}/translations.qrc)
endif()

# ==================================================================================
# Disable Auto Update
# ==================================================================================
if(qxray_DISABLE_AUTO_UPDATE)
    add_definitions(-DDISABLE_AUTO_UPDATE)
endif()

# ==================================================================================
# qxray Build Info
# ==================================================================================
if(qxray_BUILD_INFO)
    set(_qxray_BUILD_INFO_STR_ "${qxray_BUILD_INFO}")
elseif(DEFINED ENV{_qxray_BUILD_INFO_})
    set(_qxray_BUILD_INFO_STR_ "$ENV{_qxray_BUILD_INFO_}")
else()
    set(_qxray_BUILD_INFO_STR_ "qxray from manual build")
endif()

if(qxray_BUILD_EXTRA_INFO)
    set(_qxray_BUILD_EXTRA_INFO_STR_ "${qxray_BUILD_EXTRA_INFO}")
elseif(DEFINED ENV{_qxray_BUILD_EXTRA_INFO_})
    set(_qxray_BUILD_EXTRA_INFO_STR_ "$ENV{_qxray_BUILD_EXTRA_INFO_}")
else()
    set(_qxray_BUILD_EXTRA_INFO_STR_ "${qxray_VERSION_STRING}:${qxray_BUILD_VERSION}")
endif()

set(qxray_BUILD_INFO ${_qxray_BUILD_INFO_STR_})
set(qxray_BUILD_EXTRA_INFO ${_qxray_BUILD_EXTRA_INFO_STR_})

add_definitions(-D_qxray_BUILD_INFO_STR_="${_qxray_BUILD_INFO_STR_}")
add_definitions(-D_qxray_BUILD_EXTRA_INFO_STR_="${_qxray_BUILD_EXTRA_INFO_STR_}")
message("qxray Version: ${_qxray_BUILD_INFO_STR_} - ${_qxray_BUILD_EXTRA_INFO_STR_}")

# ==================================================================================
# 3rdparty Sources
# ==================================================================================
include(cmake/libuv.cmake)
include(cmake/libcurl.cmake)
include(cmake/libsemver.cmake)
include(cmake/backend.cmake)
include(3rdparty/QJsonStruct/QJsonStruct.cmake)

# ==================================================================================
# qxray Base, Qt Libraries, qxray GUI Libraries, libThreads
# ==================================================================================
find_package(Threads REQUIRED)
find_package(${QV_QT_LIBNAME} ${QV_QT_MAJOR_VERSION}.${QV_QT_MINOR_VERSION} COMPONENTS Core Network REQUIRED)
list(APPEND qxray_QT_LIBS ${QV_QT_LIBNAME}::Core ${QV_QT_LIBNAME}::Network)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

if(qxray_USE_QML)
    find_package(${QV_QT_LIBNAME} ${QV_QT_MAJOR_VERSION}.${QV_QT_MINOR_VERSION} COMPONENTS Qml Quick Widgets Svg QuickControls2 Gui REQUIRED)
    list(APPEND qxray_QT_LIBS
        ${QV_QT_LIBNAME}::Quick
        ${QV_QT_LIBNAME}::Qml
        ${QV_QT_LIBNAME}::Widgets
        ${QV_QT_LIBNAME}::Svg
        ${QV_QT_LIBNAME}::QuickControls2
        ${QV_QT_LIBNAME}::Gui)
    set(_qxray_HAS_GUI_INTERNAL_ ON)
elseif(qxray_USE_QWIDGET)
    find_package(${QV_QT_LIBNAME} ${QV_QT_MAJOR_VERSION}.${QV_QT_MINOR_VERSION} COMPONENTS Widgets Svg Gui REQUIRED)
    list(APPEND qxray_QT_LIBS
        ${QV_QT_LIBNAME}::Widgets
        ${QV_QT_LIBNAME}::Svg
        ${QV_QT_LIBNAME}::Gui)
    set(_qxray_HAS_GUI_INTERNAL_ ON)
else()
endif()

# qxray baselib sources
include(cmake/components/qxray-base.cmake)
add_subdirectory(src/plugin-interface EXCLUDE_FROM_ALL)

if(qxray_HAS_SINGLEAPPLICATION)
    include(cmake/singleapplication.cmake)
else()
    add_definitions(-Dqxray_NO_SINGLEAPPLICATON)
endif()

add_library(qxray_baselib STATIC
    ${qxray_BASE_SOURCES}
    ${SINGLEAPPLICATION_SOURCES}
    ${LIBSEMVER_SOURCES}
    ${PROTO_SRCS}
    ${PROTO_HDRS}
    ${API_GRPC_SRCS}
    ${API_PROTO_SRCS}
    # Required so AUTOMOC generates the v5 kernel signal meta-object.
    ${CMAKE_CURRENT_SOURCE_DIR}/src/plugin-interface/include/QvPlugin/Handlers/KernelHandler.hpp
    )

# QvTranslator.cpp uses qxray_TRANSLATION_PATH as a C++ expression. Pass it
# through target_compile_definitions() so its embedded string literals are not
# wrapped in a second pair of quotes by add_definitions().
if(qxray_TRANSLATION_PATH AND NOT qxray_TRANSLATION_PATH STREQUAL "unset")
    target_compile_definitions(qxray_baselib PRIVATE
        "qxray_TRANSLATION_PATH=${qxray_TRANSLATION_PATH}"
        )
endif()

# Prefer a CMake package config (vcpkg, Homebrew, Debian trixie), but fall back
# to CMake's FindOpenSSL module for distro packages such as Ubuntu 24.04's
# libssl-dev, which provides headers, libraries and pkg-config metadata only.
find_package(OpenSSL CONFIG QUIET)
if(NOT TARGET OpenSSL::Crypto)
    find_package(OpenSSL MODULE REQUIRED)
endif()
if(NOT TARGET OpenSSL::Crypto)
    message(FATAL_ERROR "OpenSSL was found without its OpenSSL::Crypto imported target")
endif()

target_link_libraries(qxray_baselib
    PUBLIC qxray::QvPluginInterface
    ${qxray_QT_LIBS}
    ${qxray_BACKEND_LIBRARY}
    ${LibUV_LIBRARIES}
    ${CURL_LIBRARIES}
    ${SINGLEAPPLICATION_LIBRARY}
    OpenSSL::Crypto
    Threads::Threads
    )

if(WIN32)
    target_link_libraries(qxray_baselib PUBLIC iphlpapi ws2_32)
endif()

target_include_directories(qxray_baselib PUBLIC
    ${CMAKE_BINARY_DIR}
    ${qxray_BASEDIR_COMPONENTS}
    ${LibUV_INCLUDE_DIR}
    ${SINGLEAPPLICATION_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    )

# ==================================================================================
# YAML support for Clash-compatible subscription formats
# ==================================================================================
set(YAML_CPP_BUILD_CONTRIB OFF CACHE BOOL "" FORCE)
set(YAML_CPP_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(YAML_CPP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(YAML_CPP_INSTALL OFF CACHE BOOL "" FORCE)
set(YAML_CPP_FORMAT_SOURCE OFF CACHE BOOL "" FORCE)
set(YAML_BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
# yaml-cpp still requests CMake 3.4. Scope the compatibility override to that
# dependency only; qxray itself and its other dependencies must meet 3.28+.
# Remove this block when the bundled yaml-cpp updates its minimum version.
if(CMAKE_VERSION VERSION_GREATER_EQUAL "4.0")
    if(DEFINED CMAKE_POLICY_VERSION_MINIMUM)
        set(_qxray_SAVED_POLICY_MIN "${CMAKE_POLICY_VERSION_MINIMUM}")
    endif()
    set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
    add_subdirectory(3rdparty/yaml-cpp EXCLUDE_FROM_ALL)
    if(DEFINED _qxray_SAVED_POLICY_MIN)
        set(CMAKE_POLICY_VERSION_MINIMUM "${_qxray_SAVED_POLICY_MIN}")
        unset(_qxray_SAVED_POLICY_MIN)
    else()
        unset(CMAKE_POLICY_VERSION_MINIMUM)
    endif()
else()
    add_subdirectory(3rdparty/yaml-cpp EXCLUDE_FROM_ALL)
endif()

# ==================================================================================
# qxray Builtin Plugins
# ==================================================================================
if(qxray_HAS_BUILTIN_PLUGINS)
    include(src/plugins/protocols/QvPlugin-BuiltinProtocolSupport.cmake)
    include(src/plugins/subscription-adapters/QvPlugin-BuiltinSubscriptionAdapters.cmake)
    #include(src/plugins/utils/QvPlugin-BuiltinUtils.cmake)
endif()

# ==================================================================================
# qxray UI Frontend
# ==================================================================================
if(_qxray_HAS_GUI_INTERNAL_)
    add_definitions(-Dqxray_GUI)
    include(cmake/qrencode.cmake)

    include(cmake/components/qxray-ui.cmake)
    list(APPEND qxray_UI_SOURCES ${qxray_UI_COMMON_SOURCES})

    if(qxray_USE_QML)
        add_definitions(-Dqxray_GUI_QML)
        include(cmake/components/qxray-ui-qml.cmake)
        list(APPEND qxray_UI_SOURCES ${qxray_QML_SOURCES})
    elseif(qxray_USE_QWIDGET)
        add_definitions(-Dqxray_GUI_QWIDGETS)
        include(cmake/components/qxray-ui-widget.cmake)
        list(APPEND qxray_UI_SOURCES ${qxray_UI_WIDGET_SOURCES})
        #
        if (qxray_HAS_BUILTIN_THEMES)
            include(3rdparty/uistyles/uistyles.cmake)
            list(APPEND qxray_QRC_RESOURCES ${UISTYLE_QRCS})
        endif()
        #
        include(cmake/qnodeeditor.cmake)
        list(APPEND qxray_QRC_RESOURCES ${QNODEEDITOR_QRC_RESOURCES})
    endif()
else()
    add_definitions(-Dqxray_CLI)
    include(cmake/components/qxray-cli.cmake)
    list(APPEND qxray_UI_SOURCES ${qxray_CLI_SOURCES})
endif()

# Platform Dependent Sources
include(cmake/components/qxray-platform.cmake)
include(cmake/translations.cmake)

list(APPEND qxray_QRC_RESOURCES
    ${CMAKE_SOURCE_DIR}/resources.qrc
    ${CMAKE_SOURCE_DIR}/resources.new.qrc
    )

set(qxray_FULL_SOURCES
    ${qxray_RC}
    ${CMAKE_CURRENT_LIST_DIR}/src/main.cpp
    ${qxray_UI_SOURCES}
    ${qxray_PLATFORM_SOURCES}
    ${qxray_EMBED_TRANSLATION_QRC}
    ${qxray_QRC_RESOURCES}
    ${qxray_QM_FILES}
    )

QVLOG(qxray_QM_FILES)
QVLOG(qxray_QRC_RESOURCES)

qt6_add_executable(qxray ${GUI_TYPE} ${qxray_FULL_SOURCES})

# set_target_properties(MAIN PROPERTIES OUTPUT_NAME "qxray")

if(ANDROID)
    qvlog(ANDROID_EXTRA_LIBS)
    set_property(TARGET qxray PROPERTY QT_ANDROID_EXTRA_LIBS ${ANDROID_EXTRA_LIBS})
    set_property(TARGET qxray PROPERTY QT_ANDROID_PACKAGE_SOURCE_DIR ${CMAKE_SOURCE_DIR}/assets/android)
endif()

target_include_directories(qxray PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_BINARY_DIR}
    ${QNODEEDITOR_INCLUDE_PATH}
    ${Protobuf_INCLUDE_DIRS}
    )

target_link_libraries(qxray PUBLIC
    qxray_baselib
    ${QNODEEDITOR_LIBRARY}
    ${qxray_PLATFORM_LIBS}
    ${qxray_QRENCODE_LIBRARY}
    )
if(TARGET qxray::AllPlugins)
    target_link_libraries(qxray PRIVATE qxray::AllPlugins)
endif()


# ==================================================================================
# qxray Unit Tests
# ==================================================================================
if (BUILD_TESTING)
    include(CTest)
    add_subdirectory(test)
endif()

# ==================================================================================
# Platform-dependent installation process and deployment
# ==================================================================================
if(APPLE)
    include(cmake/platforms/macos.cmake)
elseif(UNIX AND NOT APPLE AND NOT WIN32 AND NOT ANDROID)
    include(cmake/platforms/linux.cmake)
elseif(WIN32)
    include(cmake/platforms/windows.cmake)
endif()


# ==================================================================================
# Print qxray Build Statistics
# ==================================================================================
get_target_property(qxray_BASE_LINK_LIBS qxray_baselib LINK_LIBRARIES)
get_target_property(qxray_EXEC_LINK_LIBS qxray LINK_LIBRARIES)
QVLOG(qxray_BUILD_VERSION)
QVLOG(qxray_VERSION_STRING)
QVLOG(CMAKE_INSTALL_PREFIX)
QVLOG(CMAKE_BINARY_DIR)
QVLOG(qxray_BASE_LINK_LIBS)
QVLOG(qxray_EXEC_LINK_LIBS)
message("")
message("======== qxray Build Statistics ========")
message("${qxray_BUILD_STATS}")
message("=========================================")
message("")
