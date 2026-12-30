set(qxray_QML_BASEDIR ${CMAKE_SOURCE_DIR}/src/ui/qml)
set(qxray_QML_SOURCES
    ${qxray_QML_BASEDIR}/qmlresx.qrc
    ${qxray_QML_BASEDIR}/qxrayQMLApplication.hpp
    ${qxray_QML_BASEDIR}/qxrayQMLApplication.cpp
    ${qxray_QML_BASEDIR}/qxrayQMLProperty.cpp
    ${qxray_QML_BASEDIR}/qxrayQMLProperty.hpp
    )

if(qxray_QML_LIVE_UPDATE)
    add_definitions(-Dqxray_QMLLIVE_DEBUG=1)
    find_library(QMLLIVE_LIBS qmllive)
    link_libraries(-lqmllive)
endif()
