# Install layout and Debian package for the Cardputer Zero (the layout the APPLaunch launcher
# expects for store apps):
#   /usr/share/APPLaunch/bin/fieldrack
#   /usr/share/APPLaunch/applications/fieldrack.desktop
#   /usr/share/APPLaunch/share/images/fieldrack.png
#   /usr/share/fieldrack/fonts/
# Build: scripts/build-deb.sh

set(FIELDRACK_MAINTAINER "Moo93egy <218486756+Moo93egy@users.noreply.github.com>"
    CACHE STRING "Maintainer field of the .deb (the store rejects a placeholder)")

install(TARGETS fieldrack RUNTIME DESTINATION share/APPLaunch/bin COMPONENT fieldrack)
install(FILES "${PROJECT_SOURCE_DIR}/packaging/fieldrack.desktop" DESTINATION share/APPLaunch/applications COMPONENT fieldrack)
install(FILES "${PROJECT_SOURCE_DIR}/assets/images/fieldrack.png" DESTINATION share/APPLaunch/share/images COMPONENT fieldrack)
install(DIRECTORY "${PROJECT_SOURCE_DIR}/assets/fonts/" DESTINATION share/fieldrack/fonts COMPONENT fieldrack)
install(FILES "${PROJECT_SOURCE_DIR}/LICENSE" DESTINATION share/doc/fieldrack RENAME copyright COMPONENT fieldrack)
install(FILES "${PROJECT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md" DESTINATION share/doc/fieldrack COMPONENT fieldrack)

set(CPACK_GENERATOR "DEB")
set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
set(CPACK_PACKAGE_NAME "fieldrack")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_CONTACT "${FIELDRACK_MAINTAINER}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "FieldRack: Modbus and PROFINET simulator for the Cardputer Zero")
set(CPACK_PACKAGE_DESCRIPTION
    "Plays a Modbus TCP or RTU server or client, a PROFINET IO device or a PROFINET IO controller on the Ethernet port or a USB RS-485 adapter, with your own signal list. For testing on the bench. Unofficial, not affiliated with the Modbus Organization, Schneider Electric or PROFIBUS and PROFINET International.")
set(CPACK_STRIP_FILES FALSE)  # keep symbols: crash reports name the functions
set(CPACK_DEB_COMPONENT_INSTALL ON)
set(CPACK_COMPONENTS_ALL fieldrack)
set(CPACK_DEBIAN_FIELDRACK_PACKAGE_NAME "fieldrack")
set(CPACK_DEBIAN_FIELDRACK_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE "arm64")
set(CPACK_DEBIAN_PACKAGE_SECTION "net")
set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "https://github.com/Moo93egy/cardputer-zero-apps")
# Cross builds cannot run dpkg-shlibdeps; these are the Debian 13 package names.
set(CPACK_DEBIAN_FIELDRACK_PACKAGE_DEPENDS
    "libc6 (>= 2.38), libstdc++6 (>= 13), libgcc-s1, libfreetype6, libssl3t64 | libssl3, libcap2-bin")
set(CPACK_DEBIAN_FIELDRACK_PACKAGE_RECOMMENDS "udisks2")
# postinst gives the binary the network capabilities it needs, so it runs without root.
set(CPACK_DEBIAN_FIELDRACK_PACKAGE_CONTROL_EXTRA "${PROJECT_SOURCE_DIR}/packaging/postinst")
set(CPACK_DEBIAN_PACKAGE_CONTROL_STRICT_PERMISSION TRUE)
include(CPack)
