# Install layout and Debian package for the Cardputer Zero (the layout the APPLaunch launcher
# expects for store apps):
#   /usr/share/APPLaunch/bin/portalpass
#   /usr/share/APPLaunch/applications/portalpass.desktop
#   /usr/share/APPLaunch/share/images/portalpass.png
#   /usr/share/portalpass/fonts/
# Build: scripts/build-deb.sh

set(PORTALPASS_MAINTAINER "Moo93egy <218486756+Moo93egy@users.noreply.github.com>"
    CACHE STRING "Maintainer field of the .deb (the store rejects a placeholder)")

install(TARGETS portalpass RUNTIME DESTINATION share/APPLaunch/bin COMPONENT portalpass)
install(FILES "${PROJECT_SOURCE_DIR}/packaging/portalpass.desktop" DESTINATION share/APPLaunch/applications COMPONENT portalpass)
install(FILES "${PROJECT_SOURCE_DIR}/assets/images/portalpass.png" DESTINATION share/APPLaunch/share/images COMPONENT portalpass)
install(DIRECTORY "${PROJECT_SOURCE_DIR}/assets/fonts/" DESTINATION share/portalpass/fonts COMPONENT portalpass)
install(FILES "${PROJECT_SOURCE_DIR}/LICENSE" DESTINATION share/doc/portalpass RENAME copyright COMPONENT portalpass)
install(FILES "${PROJECT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md" DESTINATION share/doc/portalpass COMPONENT portalpass)

set(CPACK_GENERATOR "DEB")
set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
set(CPACK_PACKAGE_NAME "portalpass")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_CONTACT "${PORTALPASS_MAINTAINER}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "PortalPass: sign in to Wi-Fi networks with a login page")
set(CPACK_PACKAGE_DESCRIPTION
    "Finds the sign-in page of a Wi-Fi network, signs in with your own account and says what is wrong when it fails: name lookups taken over by a VPN, untrusted certificates, a wrong clock. Opens script-heavy pages in Chromium and writes a report without passwords.")
set(CPACK_STRIP_FILES FALSE)  # keep symbols: crash reports name the functions
set(CPACK_DEB_COMPONENT_INSTALL ON)
set(CPACK_COMPONENTS_ALL portalpass)
set(CPACK_DEBIAN_PORTALPASS_PACKAGE_NAME "portalpass")
set(CPACK_DEBIAN_PORTALPASS_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE "arm64")
set(CPACK_DEBIAN_PACKAGE_SECTION "net")
set(CPACK_DEBIAN_PORTALPASS_PACKAGE_RECOMMENDS "network-manager")
set(CPACK_DEBIAN_PORTALPASS_PACKAGE_SUGGESTS "chromium-headless-shell | chromium")
set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "https://github.com/Moo93egy/cardputer-zero-apps")
# Cross builds cannot run dpkg-shlibdeps; these are the Debian 13 package names.
set(CPACK_DEBIAN_PORTALPASS_PACKAGE_DEPENDS
    "libc6 (>= 2.38), libstdc++6 (>= 13), libgcc-s1, libcurl4t64 | libcurl4, libfreetype6, libpng16-16t64 | libpng16-16, libssl3t64 | libssl3")
set(CPACK_DEBIAN_PACKAGE_CONTROL_STRICT_PERMISSION TRUE)
include(CPack)
