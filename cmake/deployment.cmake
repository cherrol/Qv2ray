# Packaging
# qxray Development and Research WorkGroup
set(CPACK_PACKAGE_VENDOR "qxray Development Group")
set(CPACK_PACKAGE_VERSION ${qxray_VERSION_STRING})
set(CPACK_PACKAGE_DESCRIPTION "Cross-platform Xray/V2Ray Client written in Qt.")
set(CPACK_PACKAGE_HOMEPAGE_URL "https://qxray.net")
set(CPACK_PACKAGE_ICON "${CMAKE_SOURCE_DIR}/assets/icons/qxray.ico")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_SOURCE_DIR}/LICENSE")

if(WIN32)
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION .)
    if(BUILD_NSIS)
        add_definitions(-Dqxray_NO_ASIDECONFIG)
        # makensis only resolves !include with native (backslash) paths.
        file(TO_NATIVE_PATH "${CMAKE_SOURCE_DIR}/packaging/windows/nsis/stop-processes.nsh" qxray_STOP_PROCESSES_NSH)
        set(CPACK_PACKAGE_ICON "${CMAKE_SOURCE_DIR}/assets/icons\\\\qxray.ico")
        set(CPACK_GENERATOR "NSIS")
        set(CPACK_NSIS_MUI_ICON "${CMAKE_SOURCE_DIR}/assets/icons/qxray.ico")
        set(CPACK_NSIS_MUI_UNIICON "${CMAKE_SOURCE_DIR}/assets/icons/qxray.ico")
        set(CPACK_NSIS_DISPLAY_NAME "qxray")
        set(CPACK_NSIS_PACKAGE_NAME "qxray")
        set(CPACK_NSIS_EXTRA_PREINSTALL_COMMANDS "
            !include \\\"${qxray_STOP_PROCESSES_NSH}\\\"
            !insertmacro QV_STOP_PROCESSES_IN_DIR $INSTDIR preinstall
            ")
        set(CPACK_NSIS_EXTRA_INSTALL_COMMANDS "
            CreateShortCut \\\"$DESKTOP\\\\qxray.lnk\\\" \\\"$INSTDIR\\\\qxray.exe\\\"
            CreateDirectory \\\"$SMPROGRAMS\\\\$STARTMENU_FOLDER\\\\qxray\\\"
            CreateShortCut \\\"$SMPROGRAMS\\\\$STARTMENU_FOLDER\\\\qxray\\\\qxray.lnk\\\" \\\"$INSTDIR\\\\qxray.exe\\\"
            WriteRegStr HKLM \\\"Software\\\\Microsoft\\\\Windows\\\\CurrentVersion\\\\Uninstall\\\\qxray\\\" \\\"DisplayIcon\\\" \\\"$INSTDIR\\\\qxray.exe\\\"
            WriteRegStr HKLM \\\"Software\\\\Microsoft\\\\Windows\\\\CurrentVersion\\\\Uninstall\\\\qxray\\\" \\\"HelpLink\\\" \\\"https://qxray.net\\\"
            WriteRegStr HKLM \\\"Software\\\\Microsoft\\\\Windows\\\\CurrentVersion\\\\Uninstall\\\\qxray\\\" \\\"InstallLocation\\\" \\\"$INSTDIR\\\"
            WriteRegStr HKLM \\\"Software\\\\Microsoft\\\\Windows\\\\CurrentVersion\\\\Uninstall\\\\qxray\\\" \\\"URLUpdateInfo\\\" \\\"https://github.com/qxray/qxray/releases\\\"
            WriteRegStr HKLM \\\"Software\\\\Microsoft\\\\Windows\\\\CurrentVersion\\\\Uninstall\\\\qxray\\\" \\\"URLInfoAbout\\\" \\\"https://github.com/qxray/qxray\\\"
            ")
        set(CPACK_NSIS_EXTRA_UNINSTALL_COMMANDS "
            !include \\\"${qxray_STOP_PROCESSES_NSH}\\\"
            !insertmacro QV_STOP_PROCESSES_IN_DIR $INSTDIR uninstall
            Delete \\\"$DESKTOP\\\\qxray.lnk\\\"
            Delete \\\"$SMPROGRAMS\\\\$STARTMENU_FOLDER\\\\qxray\\\\qxray.lnk\\\"
            RMDir \\\"$SMPROGRAMS\\\\$STARTMENU_FOLDER\\\\qxray\\\"
            DeleteRegKey HKLM \\\"Software\\\\Microsoft\\\\Windows\\\\CurrentVersion\\\\Uninstall\\\\qxray\\\"
            ")
        set(CPACK_PACKAGE_INSTALL_DIRECTORY "qxray")
    endif()
endif()

if(APPLE)
    set(CPACK_GENERATOR "DragNDrop")
    if(DS_STORE_SCRIPT)
        set(CPACK_DMG_DS_STORE_SETUP_SCRIPT "${CMAKE_SOURCE_DIR}/cmake/CMakeDMGSetup.scpt")
    endif()
    set(CPACK_DMG_BACKGROUND_IMAGE "${CMAKE_SOURCE_DIR}/assets/CMakeDMGBackground.png")
    configure_file("${CMAKE_SOURCE_DIR}/assets/package_dmg.json.in" "${CMAKE_SOURCE_DIR}/assets/package_dmg.json" @ONLY)
endif()

include(CPack)

# Directories to look for dependencies
set(DIRS "${CMAKE_BINARY_DIR}")

# Path used for searching by FIND_XXX(), with appropriate suffixes added
if(CMAKE_PREFIX_PATH)
    foreach(dir ${CMAKE_PREFIX_PATH})
        list(APPEND DIRS "${dir}/bin" "${dir}/lib")
    endforeach()
endif()

# Append Qt's lib folder which is two levels above Qt6Core_DIR.
list(APPEND DIRS "${Qt6Core_DIR}/../..")

list(APPEND DIRS "/usr/local/lib")
list(APPEND DIRS "/usr/lib")

include(InstallRequiredSystemLibraries)

message(STATUS "APPS: ${APPS}")
message(STATUS "QT_PLUGINS: ${QT_PLUGINS}")
message(STATUS "DIRS: ${DIRS}")

install(CODE "
    include(BundleUtilities)
    fixup_bundle(\"${APPS}\"   \"\"   \"${DIRS}\")
    " COMPONENT Runtime)
