# Install layout and Debian package for the Cardputer Zero (the layout the APPLaunch launcher
# expects for store apps):
#   /usr/share/APPLaunch/bin/zonekeeper           the app
#   /usr/share/zonekeeper/zonekeeperd             the background server
#   /usr/lib/systemd/system/zonekeeper.{service,socket}
#   /usr/share/APPLaunch/applications/zonekeeper.desktop
#   /usr/share/APPLaunch/share/images/zonekeeper.png
#   /usr/share/zonekeeper/fonts/
# Build: scripts/build-deb.sh

set(ZONEKEEPER_MAINTAINER "Moo93egy <218486756+Moo93egy@users.noreply.github.com>"
    CACHE STRING "Maintainer field of the .deb (the store rejects a placeholder)")

install(TARGETS zonekeeper RUNTIME DESTINATION share/APPLaunch/bin COMPONENT zonekeeper)
install(TARGETS zonekeeperd RUNTIME DESTINATION share/zonekeeper COMPONENT zonekeeper)
install(FILES "${PROJECT_SOURCE_DIR}/packaging/zonekeeper.service" "${PROJECT_SOURCE_DIR}/packaging/zonekeeper.socket"
        DESTINATION lib/systemd/system COMPONENT zonekeeper)
install(FILES "${PROJECT_SOURCE_DIR}/packaging/zonekeeper.desktop" DESTINATION share/APPLaunch/applications COMPONENT zonekeeper)
install(FILES "${PROJECT_SOURCE_DIR}/assets/images/zonekeeper.png" DESTINATION share/APPLaunch/share/images COMPONENT zonekeeper)
install(DIRECTORY "${PROJECT_SOURCE_DIR}/assets/fonts/" DESTINATION share/zonekeeper/fonts COMPONENT zonekeeper)
install(FILES "${PROJECT_SOURCE_DIR}/LICENSE" DESTINATION share/doc/zonekeeper RENAME copyright COMPONENT zonekeeper)
install(FILES "${PROJECT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md" DESTINATION share/doc/zonekeeper COMPONENT zonekeeper)

set(CPACK_GENERATOR "DEB")
set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
set(CPACK_PACKAGE_NAME "zonekeeper")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_CONTACT "${ZONEKEEPER_MAINTAINER}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "ZoneKeeper: name server (DNS) for your network, managed on the device")
set(CPACK_PACKAGE_DESCRIPTION
    "Answers name lookups of the machines on the Wi-Fi and Ethernet networks you choose: own zones and records, names for machines that follow them to a new address, rules per machine, a live list of questions, forwarding with a cache, and zone transfer to secondary servers.")
set(CPACK_STRIP_FILES FALSE)  # keep symbols: crash reports name the functions
set(CPACK_DEB_COMPONENT_INSTALL ON)
set(CPACK_COMPONENTS_ALL zonekeeper)
set(CPACK_DEBIAN_ZONEKEEPER_PACKAGE_NAME "zonekeeper")
set(CPACK_DEBIAN_ZONEKEEPER_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE "arm64")
set(CPACK_DEBIAN_PACKAGE_SECTION "net")
set(CPACK_DEBIAN_ZONEKEEPER_PACKAGE_RECOMMENDS "network-manager")
set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "https://github.com/Moo93egy/cardputer-zero-apps")
# Cross builds cannot run dpkg-shlibdeps; these are the Debian 13 package names.
set(CPACK_DEBIAN_ZONEKEEPER_PACKAGE_DEPENDS
    "libc6 (>= 2.38), libstdc++6 (>= 13), libgcc-s1, libfreetype6, systemd")
set(CPACK_DEBIAN_ZONEKEEPER_PACKAGE_CONTROL_EXTRA
    "${PROJECT_SOURCE_DIR}/packaging/postinst;${PROJECT_SOURCE_DIR}/packaging/prerm;${PROJECT_SOURCE_DIR}/packaging/postrm")
set(CPACK_DEBIAN_PACKAGE_CONTROL_STRICT_PERMISSION TRUE)
include(CPack)
