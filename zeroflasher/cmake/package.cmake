# Install layout and Debian package for the Cardputer Zero (the layout the APPLaunch launcher
# expects for store apps):
#   /usr/share/APPLaunch/bin/zeroflasher
#   /usr/share/APPLaunch/applications/zeroflasher.desktop
#   /usr/share/APPLaunch/share/images/zeroflasher.png
#   /usr/share/zeroflasher/fonts/
# Build: scripts/build-deb.sh

set(ZEROFLASHER_MAINTAINER "Moo93egy <218486756+Moo93egy@users.noreply.github.com>"
    CACHE STRING "Maintainer field of the .deb (the store rejects a placeholder)")

install(TARGETS zeroflasher RUNTIME DESTINATION share/APPLaunch/bin COMPONENT zeroflasher)
install(FILES "${PROJECT_SOURCE_DIR}/packaging/zeroflasher.desktop" DESTINATION share/APPLaunch/applications COMPONENT zeroflasher)
install(FILES "${PROJECT_SOURCE_DIR}/assets/images/zeroflasher.png" DESTINATION share/APPLaunch/share/images COMPONENT zeroflasher)
install(DIRECTORY "${PROJECT_SOURCE_DIR}/assets/fonts/" DESTINATION share/zeroflasher/fonts COMPONENT zeroflasher)
install(FILES "${PROJECT_SOURCE_DIR}/LICENSE" DESTINATION share/doc/zeroflasher RENAME copyright COMPONENT zeroflasher)
install(FILES "${PROJECT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md" "${PROJECT_SOURCE_DIR}/LICENSE-APACHE-2.0" DESTINATION share/doc/zeroflasher COMPONENT zeroflasher)

set(CPACK_GENERATOR "DEB")
set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
set(CPACK_PACKAGE_NAME "zeroflasher")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_CONTACT "${ZEROFLASHER_MAINTAINER}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "ZeroFlasher: write firmware to ESP32 boards over USB")
set(CPACK_PACKAGE_DESCRIPTION
    "Writes .bin files from the SD card or a USB drive to ESP32 boards, checks them, backs up and erases the flash, and shows the serial log. Unofficial, not affiliated with Espressif Systems.")
set(CPACK_STRIP_FILES FALSE)  # keep symbols: crash reports name the functions
set(CPACK_DEB_COMPONENT_INSTALL ON)
set(CPACK_COMPONENTS_ALL zeroflasher)
set(CPACK_DEBIAN_ZEROFLASHER_PACKAGE_NAME "zeroflasher")
set(CPACK_DEBIAN_ZEROFLASHER_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE "arm64")
set(CPACK_DEBIAN_PACKAGE_SECTION "electronics")
set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "https://github.com/Moo93egy/cardputer-zero-apps")
# Cross builds cannot run dpkg-shlibdeps; these are the Debian 13 package names.
set(CPACK_DEBIAN_ZEROFLASHER_PACKAGE_DEPENDS
    "libc6 (>= 2.38), libstdc++6 (>= 13), libgcc-s1, libfreetype6, zlib1g")
set(CPACK_DEBIAN_PACKAGE_CONTROL_STRICT_PERMISSION TRUE)
include(CPack)
