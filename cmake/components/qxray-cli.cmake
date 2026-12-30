set(qxray_CLI_BASEDIR ${CMAKE_SOURCE_DIR}/src/ui/cli)
add_definitions(-DQAPPLICATION_CLASS=QCoreApplication)

set(qxray_CLI_SOURCES
    ${qxray_CLI_BASEDIR}/qxrayCliApplication.hpp
    ${qxray_CLI_BASEDIR}/qxrayCliApplication.cpp)
