# Install layout and the Debian package for the Cardputer Zero.
#
#   /usr/share/APPLaunch/bin/labdash                 the program (APPLaunch starts it)
#   /usr/share/APPLaunch/applications/labdash.desktop
#   /usr/share/APPLaunch/share/images/labdash.png    launcher icon
#   /usr/share/labdash/fonts, demo/, config.example.json
#
# Build:  cmake --build build && (cd build && cpack -G DEB)   or scripts/build-deb.sh

set(LABDASH_MAINTAINER "Moo93egy <218486756+Moo93egy@users.noreply.github.com>"
    CACHE STRING "Maintainer field of the .deb (the Store rejects a placeholder)")

install(TARGETS labdash RUNTIME DESTINATION share/APPLaunch/bin COMPONENT labdash)
install(FILES "${PROJECT_SOURCE_DIR}/packaging/labdash.desktop" DESTINATION share/APPLaunch/applications COMPONENT labdash)
install(FILES "${PROJECT_SOURCE_DIR}/assets/images/labdash.png" DESTINATION share/APPLaunch/share/images COMPONENT labdash)
install(DIRECTORY "${PROJECT_SOURCE_DIR}/assets/fonts/" DESTINATION share/labdash/fonts COMPONENT labdash)
install(DIRECTORY "${PROJECT_SOURCE_DIR}/assets/demo/" DESTINATION share/labdash/demo COMPONENT labdash)
install(FILES "${PROJECT_SOURCE_DIR}/config/config.example.json" DESTINATION share/labdash COMPONENT labdash)
install(FILES "${PROJECT_SOURCE_DIR}/LICENSE" DESTINATION share/doc/labdash RENAME copyright COMPONENT labdash)
install(FILES "${PROJECT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md" DESTINATION share/doc/labdash COMPONENT labdash)

set(CPACK_GENERATOR "DEB")
set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
set(CPACK_PACKAGE_NAME "labdash")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_CONTACT "${LABDASH_MAINTAINER}")
set(CPACK_PACKAGE_VENDOR "LabDash contributors")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Homelab dashboard for the Cardputer Zero")
set(CPACK_PACKAGE_DESCRIPTION
    "See your homelab at a glance: Pi-hole, AdGuard Home, Uptime Kuma, Proxmox, Docker, Sonarr/Radarr, qBittorrent, Jellyseerr, Home Assistant and HTTP/TCP checks.")
set(CPACK_RESOURCE_FILE_LICENSE "${PROJECT_SOURCE_DIR}/LICENSE")
set(CPACK_STRIP_FILES TRUE)
set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE "arm64")
set(CPACK_DEBIAN_PACKAGE_SECTION "net")
set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
set(CPACK_DEB_COMPONENT_INSTALL ON)
set(CPACK_COMPONENTS_ALL labdash)
set(CPACK_DEBIAN_LABDASH_PACKAGE_NAME "labdash")
set(CPACK_DEBIAN_LABDASH_PACKAGE_SHLIBDEPS ON)  # libcurl, libfreetype, libstdc++ from dpkg-shlibdeps
set(CPACK_DEBIAN_LABDASH_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_CONTROL_STRICT_PERMISSION TRUE)

include(CPack)
