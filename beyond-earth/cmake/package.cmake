# Install layout and Debian package for the Cardputer Zero (what the APPLaunch launcher expects):
#   /usr/share/APPLaunch/bin/beyond-earth
#   /usr/share/APPLaunch/applications/beyond-earth.desktop
#   /usr/share/APPLaunch/share/images/beyond-earth.png
# Build: scripts/build-deb.sh
set(BEYOND_MAINTAINER "Moo93egy <218486756+Moo93egy@users.noreply.github.com>"
    CACHE STRING "Maintainer field of the .deb (the store rejects a placeholder)")

install(TARGETS beyond-earth RUNTIME DESTINATION share/APPLaunch/bin COMPONENT beyond-earth)
install(FILES "${PROJECT_SOURCE_DIR}/packaging/beyond-earth.desktop" DESTINATION share/APPLaunch/applications COMPONENT beyond-earth)
install(FILES "${PROJECT_SOURCE_DIR}/assets/images/beyond-earth.png" DESTINATION share/APPLaunch/share/images COMPONENT beyond-earth)
install(FILES "${PROJECT_SOURCE_DIR}/LICENSE" DESTINATION share/doc/beyond-earth RENAME copyright COMPONENT beyond-earth)
install(FILES "${PROJECT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md" DESTINATION share/doc/beyond-earth COMPONENT beyond-earth)

set(CPACK_GENERATOR "DEB")
set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
set(CPACK_PACKAGE_NAME "beyond-earth")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_CONTACT "${BEYOND_MAINTAINER}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Beyond Earth: a living civilization game for the Cardputer Zero")
set(CPACK_PACKAGE_DESCRIPTION
    "Lead a nation from its first towns to a base on Mars. A pixel-art world you can zoom into, down to one person, in four eras: Space Age, Age of Dragons, Age of Sail and After the Fall.")
set(CPACK_STRIP_FILES FALSE)  # keep symbols: crash reports name the functions
set(CPACK_DEB_COMPONENT_INSTALL ON)
set(CPACK_COMPONENTS_ALL beyond-earth)
set(CPACK_DEBIAN_BEYOND-EARTH_PACKAGE_NAME "beyond-earth")
set(CPACK_DEBIAN_BEYOND-EARTH_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE "arm64")
set(CPACK_DEBIAN_PACKAGE_SECTION "games")
set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "https://github.com/Moo93egy/cardputer-zero-apps")
# Cross builds cannot run dpkg-shlibdeps; these are the Debian 13 package names. The game starts
# without libasound2 too, but then it is silent.
set(CPACK_DEBIAN_BEYOND-EARTH_PACKAGE_DEPENDS "libc6 (>= 2.38), libstdc++6 (>= 13), libgcc-s1")
set(CPACK_DEBIAN_BEYOND-EARTH_PACKAGE_RECOMMENDS "libasound2t64 | libasound2")
set(CPACK_DEBIAN_PACKAGE_CONTROL_STRICT_PERMISSION TRUE)
include(CPack)
