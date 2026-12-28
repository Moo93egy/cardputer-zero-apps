# Install layout and Debian package for the Cardputer Zero (the layout the APPLaunch launcher
# expects for store apps):
#   /usr/share/APPLaunch/bin/sitebox           the app
#   /usr/share/sitebox/siteboxd             the background server
#   /usr/lib/systemd/system/sitebox.{service,socket}
#   /usr/share/APPLaunch/applications/sitebox.desktop
#   /usr/share/APPLaunch/share/images/sitebox.png
#   /usr/share/sitebox/fonts/
# Build: scripts/build-deb.sh

set(SITEBOX_MAINTAINER "Moo93egy <218486756+Moo93egy@users.noreply.github.com>"
    CACHE STRING "Maintainer field of the .deb (the store rejects a placeholder)")

install(TARGETS sitebox RUNTIME DESTINATION share/APPLaunch/bin COMPONENT sitebox)
install(TARGETS siteboxd RUNTIME DESTINATION share/sitebox COMPONENT sitebox)
install(FILES "${PROJECT_SOURCE_DIR}/packaging/sitebox.service" "${PROJECT_SOURCE_DIR}/packaging/sitebox.socket"
        DESTINATION lib/systemd/system COMPONENT sitebox)
install(FILES "${PROJECT_SOURCE_DIR}/packaging/sitebox.desktop" DESTINATION share/APPLaunch/applications COMPONENT sitebox)
install(FILES "${PROJECT_SOURCE_DIR}/assets/images/sitebox.png" DESTINATION share/APPLaunch/share/images COMPONENT sitebox)
install(DIRECTORY "${PROJECT_SOURCE_DIR}/assets/fonts/" DESTINATION share/sitebox/fonts COMPONENT sitebox)
install(FILES "${PROJECT_SOURCE_DIR}/LICENSE" DESTINATION share/doc/sitebox RENAME copyright COMPONENT sitebox)
install(FILES "${PROJECT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md" DESTINATION share/doc/sitebox COMPONENT sitebox)

set(CPACK_GENERATOR "DEB")
set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
set(CPACK_PACKAGE_NAME "sitebox")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_CONTACT "${SITEBOX_MAINTAINER}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "SiteBox: DHCP, TFTP, FTP, NTP and syslog server for commissioning")
set(CPACK_PACKAGE_DESCRIPTION
    "The small server needed on site to set up switches and controllers: hands out addresses (DHCP, BOOTP), serves files (TFTP, FTP), gives the time (NTP) and collects messages (syslog) on the Ethernet port, each with its own switch.")
set(CPACK_STRIP_FILES FALSE)  # keep symbols: crash reports name the functions
set(CPACK_DEB_COMPONENT_INSTALL ON)
set(CPACK_COMPONENTS_ALL sitebox)
set(CPACK_DEBIAN_SITEBOX_PACKAGE_NAME "sitebox")
set(CPACK_DEBIAN_SITEBOX_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE "arm64")
set(CPACK_DEBIAN_PACKAGE_SECTION "net")
set(CPACK_DEBIAN_SITEBOX_PACKAGE_RECOMMENDS "udisks2")
set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "https://github.com/Moo93egy/cardputer-zero-apps")
# Cross builds cannot run dpkg-shlibdeps; these are the Debian 13 package names.
set(CPACK_DEBIAN_SITEBOX_PACKAGE_DEPENDS
    "libc6 (>= 2.38), libstdc++6 (>= 13), libgcc-s1, libfreetype6, systemd")
set(CPACK_DEBIAN_SITEBOX_PACKAGE_CONTROL_EXTRA
    "${PROJECT_SOURCE_DIR}/packaging/postinst;${PROJECT_SOURCE_DIR}/packaging/prerm;${PROJECT_SOURCE_DIR}/packaging/postrm")
set(CPACK_DEBIAN_PACKAGE_CONTROL_STRICT_PERMISSION TRUE)
include(CPack)
