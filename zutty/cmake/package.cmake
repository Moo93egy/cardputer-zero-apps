# Install layout and Debian package for the Cardputer Zero (the layout the APPLaunch launcher
# expects for store apps):
#   /usr/share/APPLaunch/bin/zutty-zero
#   /usr/share/APPLaunch/applications/zutty-zero.desktop
#   /usr/share/APPLaunch/share/images/zutty-zero.png
#   /usr/share/zutty-zero/fonts/
# The package is called zutty-zero because Debian has another program in a package called zutty.
# Build: scripts/build-deb.sh

set(ZUTTY_MAINTAINER "Moo93egy <218486756+Moo93egy@users.noreply.github.com>"
    CACHE STRING "Maintainer field of the .deb (the store rejects a placeholder)")

install(TARGETS zutty RUNTIME DESTINATION share/APPLaunch/bin COMPONENT app)
install(FILES "${PROJECT_SOURCE_DIR}/packaging/zutty-zero.desktop" DESTINATION share/APPLaunch/applications COMPONENT app)
install(FILES "${PROJECT_SOURCE_DIR}/assets/images/zutty-zero.png" DESTINATION share/APPLaunch/share/images COMPONENT app)
install(DIRECTORY "${PROJECT_SOURCE_DIR}/assets/fonts/" DESTINATION share/zutty-zero/fonts COMPONENT app)
install(FILES "${PROJECT_SOURCE_DIR}/LICENSE" DESTINATION share/doc/zutty-zero RENAME copyright COMPONENT app)
install(FILES "${PROJECT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md" DESTINATION share/doc/zutty-zero COMPONENT app)

set(CPACK_GENERATOR "DEB")
set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
set(CPACK_PACKAGE_NAME "zutty-zero")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_CONTACT "${ZUTTY_MAINTAINER}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Zutty: serial, SSH, Telnet and raw terminal")
set(CPACK_PACKAGE_DESCRIPTION
    "Console cables over USB, SSH, Telnet and raw connections with saved sessions, for the Cardputer Zero. Not the zutty package of Debian, which is an X terminal.")
set(CPACK_STRIP_FILES FALSE)  # keep symbols: crash reports name the functions
set(CPACK_DEB_COMPONENT_INSTALL ON)
set(CPACK_COMPONENTS_ALL app)
set(CPACK_DEBIAN_APP_PACKAGE_NAME "zutty-zero")
set(CPACK_DEBIAN_APP_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE "arm64")
set(CPACK_DEBIAN_PACKAGE_SECTION "net")
set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "https://github.com/Moo93egy/cardputer-zero-apps")
# Cross builds cannot run dpkg-shlibdeps; these are the Debian 13 package names.
set(CPACK_DEBIAN_APP_PACKAGE_DEPENDS
    "libc6 (>= 2.38), libstdc++6 (>= 13), libgcc-s1, libfreetype6, openssh-client")
set(CPACK_DEBIAN_PACKAGE_CONTROL_STRICT_PERMISSION TRUE)
include(CPack)
