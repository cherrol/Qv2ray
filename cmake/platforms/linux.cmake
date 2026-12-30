install(TARGETS qxray RUNTIME DESTINATION bin)
install(FILES ${CMAKE_SOURCE_DIR}/assets/qxray.metainfo.xml
    DESTINATION share/metainfo
    RENAME com.github.qxray.metainfo.xml)
install(FILES ${CMAKE_SOURCE_DIR}/assets/qxray.desktop DESTINATION share/applications)
install(FILES ${CMAKE_SOURCE_DIR}/assets/icons/qxray.svg DESTINATION share/icons/hicolor/scalable/apps)

set(qxray_ICON_DIMENSIONS 16 22 32 48 64 128 256 512 1024)

foreach(d ${qxray_ICON_DIMENSIONS})
    install(FILES assets/icons/qxray.${d}.png
        DESTINATION share/icons/hicolor/${d}x${d}/apps
        RENAME qxray.png)
endforeach(d)

if(NOT qxray_EMBED_TRANSLATIONS)
    install(FILES ${qxray_QM_FILES}
        DESTINATION share/qxray/lang)
endif()
