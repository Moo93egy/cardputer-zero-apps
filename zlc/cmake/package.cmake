# Install layout and Debian package for the Cardputer Zero (the layout the APPLaunch launcher
# expects for store apps):
#   /usr/share/APPLaunch/bin/zlc, zlc-player
#   /usr/share/APPLaunch/applications/zlc.desktop
#   /usr/share/APPLaunch/share/images/zlc.png
#   /usr/share/zlc/fonts/
# Build: cmake --build build-arm64 && (cd build-arm64 && cpack -G DEB)

set(ZLC_MAINTAINER "Moo93egy <218486756+Moo93egy@users.noreply.github.com>"
    CACHE STRING "Maintainer field of the .deb (the store rejects a placeholder)")

install(TARGETS zlc zlc-player RUNTIME DESTINATION share/APPLaunch/bin COMPONENT zlc)
install(FILES "${PROJECT_SOURCE_DIR}/packaging/zlc.desktop" DESTINATION share/APPLaunch/applications COMPONENT zlc)
install(FILES "${PROJECT_SOURCE_DIR}/assets/images/zlc.png" DESTINATION share/APPLaunch/share/images COMPONENT zlc)
install(DIRECTORY "${PROJECT_SOURCE_DIR}/assets/fonts/" DESTINATION share/zlc/fonts COMPONENT zlc)
install(FILES "${PROJECT_SOURCE_DIR}/LICENSE" DESTINATION share/doc/zlc RENAME copyright COMPONENT zlc)
install(FILES "${PROJECT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md" DESTINATION share/doc/zlc COMPONENT zlc)

set(CPACK_GENERATOR "DEB")
set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
set(CPACK_PACKAGE_NAME "zlc")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_CONTACT "${ZLC_MAINTAINER}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "ZLC: media player with VLC's keys for the Cardputer Zero (unofficial)")
set(CPACK_PACKAGE_DESCRIPTION
    "Plays videos, music, M3U playlists and network streams from the SD card, USB drives and the internet, on the M5Stack Cardputer Zero screen or an HDMI monitor. Unofficial, not affiliated with VideoLAN.")
set(CPACK_STRIP_FILES FALSE)  # keep symbols: crash reports name the functions
set(CPACK_DEB_COMPONENT_INSTALL ON)
set(CPACK_COMPONENTS_ALL zlc)
set(CPACK_DEBIAN_ZLC_PACKAGE_NAME "zlc")
set(CPACK_DEBIAN_ZLC_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE "arm64")
set(CPACK_DEBIAN_PACKAGE_SECTION "video")
set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "https://github.com/Moo93egy/cardputer-zero-apps")
# Cross builds cannot run dpkg-shlibdeps; these are the Debian 13 package names.
set(CPACK_DEBIAN_ZLC_PACKAGE_DEPENDS
    "libc6 (>= 2.38), libstdc++6 (>= 13), libgcc-s1, libmpv2, libegl1, libgles2, libgbm1, libcurl4t64 | libcurl4, libfreetype6")
# USB drives are mounted through it; NTFS and exFAT are in the kernel.
set(CPACK_DEBIAN_ZLC_PACKAGE_RECOMMENDS "udisks2")
set(CPACK_DEBIAN_PACKAGE_CONTROL_STRICT_PERMISSION TRUE)
include(CPack)
