# linux specific packaging
#
# `cmake --install build --prefix <dir>` makes a complete, relocatable tree:
#   bin/playnowhost                    the program
#   share/playnowhost/                 web UI, pictures, shaders, udev rule, module list, systemd unit
#   share/applications, icons, metainfo, doc
# packaging/linux/package.sh turns that tree into the AppImage, .deb, .rpm and .tar.gz.

install(DIRECTORY "${SUNSHINE_SOURCE_ASSETS_DIR}/linux/assets/"
        DESTINATION "${SUNSHINE_ASSETS_DIR}")

# used by `playnowhost setup` / `playnowhost service install` and by the packages
install(FILES "${SUNSHINE_SOURCE_ASSETS_DIR}/linux/misc/60-playnowhost.rules"
        "${SUNSHINE_SOURCE_ASSETS_DIR}/linux/misc/playnowhost-modules.conf"
        "${CMAKE_SOURCE_DIR}/packaging/linux/playnowhost.service"
        DESTINATION "${SUNSHINE_ASSETS_DIR}/linux")

# icons
install(FILES "${CMAKE_SOURCE_DIR}/playnowhost.svg"
        DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/icons/hicolor/scalable/apps")
install(FILES "${CMAKE_SOURCE_DIR}/playnowhost.png"
        DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/icons/hicolor/256x256/apps")
if(${SUNSHINE_TRAY} STREQUAL 1)
    foreach(state tray playing pausing locked)
        install(FILES "${CMAKE_SOURCE_DIR}/playnowhost.svg"
                DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/icons/hicolor/scalable/status"
                RENAME "${SUNSHINE_TRAY_PREFIX}-${state}.svg")
    endforeach()
endif()

# desktop entry and metadata
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_FQDN}.desktop"
        DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/applications")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_FQDN}.metainfo.xml"
        DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/metainfo")

# licences
install(FILES "${CMAKE_SOURCE_DIR}/LICENSE" "${CMAKE_SOURCE_DIR}/NOTICE"
        DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/doc/playnowhost")
