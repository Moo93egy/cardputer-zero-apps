# Install layout and Debian package for the Cardputer Zero (the layout the APPLaunch launcher
# expects for store apps):
#   /usr/share/APPLaunch/bin/proxzero
#   /usr/share/APPLaunch/applications/proxzero.desktop
#   /usr/share/APPLaunch/share/images/proxzero.png
#   /usr/share/proxzero/fonts/
# Build: scripts/build-deb.sh

set(PROXZERO_MAINTAINER "Moo93egy <218486756+Moo93egy@users.noreply.github.com>"
    CACHE STRING "Maintainer field of the .deb (the store rejects a placeholder)")

install(TARGETS proxzero RUNTIME DESTINATION share/APPLaunch/bin COMPONENT proxzero)
install(FILES "${PROJECT_SOURCE_DIR}/packaging/proxzero.desktop" DESTINATION share/APPLaunch/applications COMPONENT proxzero)
install(FILES "${PROJECT_SOURCE_DIR}/assets/images/proxzero.png" DESTINATION share/APPLaunch/share/images COMPONENT proxzero)
install(DIRECTORY "${PROJECT_SOURCE_DIR}/assets/fonts/" DESTINATION share/proxzero/fonts COMPONENT proxzero)
install(FILES "${PROJECT_SOURCE_DIR}/LICENSE" DESTINATION share/doc/proxzero RENAME copyright COMPONENT proxzero)
install(FILES "${PROJECT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md" DESTINATION share/doc/proxzero COMPONENT proxzero)

set(CPACK_GENERATOR "DEB")
set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
set(CPACK_PACKAGE_NAME "proxzero")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_CONTACT "${PROXZERO_MAINTAINER}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "ProxZero: unofficial Proxmox VE client for the Cardputer Zero")
set(CPACK_PACKAGE_DESCRIPTION
    "Manage Proxmox VE clusters from the Cardputer Zero: nodes, VMs and containers (start, stop, console), graphs, tasks, storage, backups and snapshots. Not affiliated with Proxmox Server Solutions GmbH.")
set(CPACK_STRIP_FILES FALSE)  # keep symbols: crash reports name the functions
set(CPACK_DEB_COMPONENT_INSTALL ON)
set(CPACK_COMPONENTS_ALL proxzero)
set(CPACK_DEBIAN_PROXZERO_PACKAGE_NAME "proxzero")
set(CPACK_DEBIAN_PROXZERO_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE "arm64")
set(CPACK_DEBIAN_PACKAGE_SECTION "admin")
set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "https://github.com/Moo93egy/cardputer-zero-apps")
# Cross builds cannot run dpkg-shlibdeps; these are the Debian 13 package names.
set(CPACK_DEBIAN_PROXZERO_PACKAGE_DEPENDS
    "libc6 (>= 2.38), libstdc++6 (>= 13), libgcc-s1, libcurl4t64 | libcurl4, libfreetype6, zlib1g, libssl3t64 | libssl3")
set(CPACK_DEBIAN_PACKAGE_CONTROL_STRICT_PERMISSION TRUE)
include(CPack)
