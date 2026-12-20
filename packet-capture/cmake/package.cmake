# Install layout and Debian package for the Cardputer Zero (the layout the APPLaunch launcher
# expects for store apps):
#   /usr/share/APPLaunch/bin/packetzero
#   /usr/share/APPLaunch/applications/packetzero.desktop
#   /usr/share/APPLaunch/share/images/packetzero.png
#   /usr/share/packetzero/fonts/
# Build: scripts/build-deb.sh

set(PACKETZERO_MAINTAINER "Moo93egy <218486756+Moo93egy@users.noreply.github.com>"
    CACHE STRING "Maintainer field of the .deb (the store rejects a placeholder)")

install(TARGETS packetzero RUNTIME DESTINATION share/APPLaunch/bin COMPONENT packetzero)
install(FILES "${PROJECT_SOURCE_DIR}/packaging/packetzero.desktop" DESTINATION share/APPLaunch/applications COMPONENT packetzero)
install(FILES "${PROJECT_SOURCE_DIR}/assets/images/packetzero.png" DESTINATION share/APPLaunch/share/images COMPONENT packetzero)
install(DIRECTORY "${PROJECT_SOURCE_DIR}/assets/fonts/" DESTINATION share/packetzero/fonts COMPONENT packetzero)
install(FILES "${PROJECT_SOURCE_DIR}/LICENSE" DESTINATION share/doc/packetzero RENAME copyright COMPONENT packetzero)
install(FILES "${PROJECT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md" DESTINATION share/doc/packetzero COMPONENT packetzero)

set(CPACK_GENERATOR "DEB")
set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
set(CPACK_PACKAGE_NAME "packetzero")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_CONTACT "${PACKETZERO_MAINTAINER}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "PacketZero: network packet capture and analyzer for the Cardputer Zero")
set(CPACK_PACKAGE_DESCRIPTION
    "Capture packets on Ethernet, Wi-Fi or USB network ports, see them decoded live (packet list, protocol details, hex), filter them, view statistics and save .pcap files to the SD card or a USB drive for Wireshark. Not affiliated with the Wireshark Foundation.")
set(CPACK_STRIP_FILES FALSE)  # keep symbols: crash reports name the functions
set(CPACK_DEB_COMPONENT_INSTALL ON)
set(CPACK_COMPONENTS_ALL packetzero)
set(CPACK_DEBIAN_PACKETZERO_PACKAGE_NAME "packetzero")
set(CPACK_DEBIAN_PACKETZERO_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE "arm64")
set(CPACK_DEBIAN_PACKAGE_SECTION "net")
set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "https://github.com/Moo93egy/cardputer-zero-apps")
# Cross builds cannot run dpkg-shlibdeps; these are the Debian 13 package names.
set(CPACK_DEBIAN_PACKETZERO_PACKAGE_DEPENDS
    "libc6 (>= 2.38), libstdc++6 (>= 13), libgcc-s1, libfreetype6, libpcap0.8t64 | libpcap0.8, libcap2-bin")
set(CPACK_DEBIAN_PACKETZERO_PACKAGE_RECOMMENDS "udisks2")
# postinst gives the binary cap_net_raw + cap_net_admin, so it captures without root.
set(CPACK_DEBIAN_PACKETZERO_PACKAGE_CONTROL_EXTRA "${PROJECT_SOURCE_DIR}/packaging/postinst")
set(CPACK_DEBIAN_PACKAGE_CONTROL_STRICT_PERMISSION TRUE)
include(CPack)
