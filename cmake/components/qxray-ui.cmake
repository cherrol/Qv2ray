set(qxray_UI_COMMON_BASEDIR ${CMAKE_SOURCE_DIR}/src/ui/common)
add_definitions(-DQAPPLICATION_CLASS=QApplication)

set(qxray_UI_COMMON_SOURCES
    # Common Utils
    ${qxray_UI_COMMON_BASEDIR}/QRCodeHelper.cpp
    ${qxray_UI_COMMON_BASEDIR}/QRCodeHelper.hpp
    ${qxray_UI_COMMON_BASEDIR}/autolaunch/QvAutoLaunch.hpp
    ${qxray_UI_COMMON_BASEDIR}/autolaunch/QvAutoLaunch.cpp
    ${qxray_UI_COMMON_BASEDIR}/LogHighlighter.hpp
    ${qxray_UI_COMMON_BASEDIR}/LogHighlighter.cpp
    # Message bus
    ${qxray_UI_COMMON_BASEDIR}/QvMessageBus.hpp
    ${qxray_UI_COMMON_BASEDIR}/QvMessageBus.cpp
    #
    ${qxray_UI_COMMON_BASEDIR}/darkmode/DarkmodeDetector.cpp
    ${qxray_UI_COMMON_BASEDIR}/darkmode/DarkmodeDetector.hpp
    #
    ${qxray_UI_COMMON_BASEDIR}/speedchart/speedwidget.cpp
    ${qxray_UI_COMMON_BASEDIR}/speedchart/speedwidget.hpp
    )
