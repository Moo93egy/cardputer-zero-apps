# Install layout and Debian package for the Cardputer Zero (the layout the APPLaunch launcher
# expects for store apps):
#   /usr/share/APPLaunch/bin/smartzeros, smartzeros-player
#   /usr/share/APPLaunch/applications/iptv-smartzeros.desktop
#   /usr/share/APPLaunch/share/images/smartzeros.png
#   /usr/share/iptv-smartzeros/fonts/
# Build: cmake --build build-arm64 && (cd build-arm64 && cpack -G DEB)

set(SMARTZEROS_MAINTAINER "Moo93egy <218486756+Moo93egy@users.noreply.github.com>"
    CACHE STRING "Maintainer field of the .deb (the store rejects a placeholder)")

install(TARGETS smartzeros smartzeros-player RUNTIME DESTINATION share/APPLaunch/bin COMPONENT smartzeros)
install(FILES "${PROJECT_SOURCE_DIR}/packaging/iptv-smartzeros.desktop" DESTINATION share/APPLaunch/applications COMPONENT smartzeros)
install(FILES "${PROJECT_SOURCE_DIR}/assets/images/smartzeros.png" DESTINATION share/APPLaunch/share/images COMPONENT smartzeros)
install(DIRECTORY "${PROJECT_SOURCE_DIR}/assets/fonts/" DESTINATION share/iptv-smartzeros/fonts COMPONENT smartzeros)
install(FILES "${PROJECT_SOURCE_DIR}/LICENSE" DESTINATION share/doc/iptv-smartzeros RENAME copyright COMPONENT smartzeros)
install(FILES "${PROJECT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md" DESTINATION share/doc/iptv-smartzeros COMPONENT smartzeros)

set(CPACK_GENERATOR "DEB")
set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
set(CPACK_PACKAGE_NAME "iptv-smartzeros")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_CONTACT "${SMARTZEROS_MAINTAINER}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "IPTV SmartZeros: unofficial IPTV player for Xtream Codes and M3U playlists")
set(CPACK_PACKAGE_DESCRIPTION
    "Live TV with a program guide and catch-up, movies and series from your own IPTV provider (Xtream Codes or M3U), on the M5Stack Cardputer Zero screen or HDMI. Provides no channels or content.")
set(CPACK_STRIP_FILES FALSE)  # keep symbols: crash reports name the functions
set(CPACK_DEB_COMPONENT_INSTALL ON)
set(CPACK_COMPONENTS_ALL smartzeros)
set(CPACK_DEBIAN_SMARTZEROS_PACKAGE_NAME "iptv-smartzeros")
set(CPACK_DEBIAN_SMARTZEROS_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE "arm64")
set(CPACK_DEBIAN_PACKAGE_SECTION "video")
set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "https://github.com/Moo93egy/cardputer-zero-apps")
# Cross builds cannot run dpkg-shlibdeps; these are the Debian 13 package names.
set(CPACK_DEBIAN_SMARTZEROS_PACKAGE_DEPENDS
    "libc6 (>= 2.38), libstdc++6 (>= 13), libgcc-s1, libmpv2, libegl1, libgles2, libgbm1, libcurl4t64 | libcurl4, libfreetype6, zlib1g")
set(CPACK_DEBIAN_PACKAGE_CONTROL_STRICT_PERMISSION TRUE)
include(CPack)
