# Install layout and Debian package for the Cardputer Zero (the layout the APPLaunch launcher
# expects for store apps):
#   /usr/share/APPLaunch/bin/finch
#   /usr/share/APPLaunch/applications/finch-jellyfin.desktop
#   /usr/share/APPLaunch/share/images/finch.png
#   /usr/share/finch-jellyfin/fonts/
# Build: cmake --build build-arm64 && (cd build-arm64 && cpack -G DEB)

set(FINCH_MAINTAINER "Moo93egy <218486756+Moo93egy@users.noreply.github.com>"
    CACHE STRING "Maintainer field of the .deb (the store rejects a placeholder)")

install(TARGETS finch RUNTIME DESTINATION share/APPLaunch/bin COMPONENT finch)
install(FILES "${PROJECT_SOURCE_DIR}/packaging/finch-jellyfin.desktop" DESTINATION share/APPLaunch/applications COMPONENT finch)
install(FILES "${PROJECT_SOURCE_DIR}/assets/images/finch.png" DESTINATION share/APPLaunch/share/images COMPONENT finch)
install(DIRECTORY "${PROJECT_SOURCE_DIR}/assets/fonts/" DESTINATION share/finch-jellyfin/fonts COMPONENT finch)
install(FILES "${PROJECT_SOURCE_DIR}/LICENSE" DESTINATION share/doc/finch-jellyfin RENAME copyright COMPONENT finch)
install(FILES "${PROJECT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md" DESTINATION share/doc/finch-jellyfin COMPONENT finch)

set(CPACK_GENERATOR "DEB")
set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
set(CPACK_PACKAGE_NAME "finch-jellyfin")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_CONTACT "${FINCH_MAINTAINER}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Finch: Jellyfin video and music client for the Cardputer Zero")
set(CPACK_PACKAGE_DESCRIPTION
    "Browse your Jellyfin server and play videos and music on the M5Stack Cardputer Zero. Not an official Jellyfin app.")
set(CPACK_STRIP_FILES FALSE)  # keep symbols: crash reports name the functions
set(CPACK_DEB_COMPONENT_INSTALL ON)
set(CPACK_COMPONENTS_ALL finch)
set(CPACK_DEBIAN_FINCH_PACKAGE_NAME "finch-jellyfin")
set(CPACK_DEBIAN_FINCH_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE "arm64")
set(CPACK_DEBIAN_PACKAGE_SECTION "video")
set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "https://github.com/Moo93egy/cardputer-zero-apps")
# Cross builds cannot run dpkg-shlibdeps; these are the Debian 13 package names.
set(CPACK_DEBIAN_FINCH_PACKAGE_DEPENDS
    "libc6 (>= 2.36), libstdc++6 (>= 13), libgcc-s1, libmpv2, libcurl4t64 | libcurl4, libfreetype6")
set(CPACK_DEBIAN_PACKAGE_CONTROL_STRICT_PERMISSION TRUE)
include(CPack)
