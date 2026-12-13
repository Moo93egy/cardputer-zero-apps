# Install rules and the Debian package, in the layout the Cardputer Zero launcher (APPLaunch) expects:
#   /usr/share/APPLaunch/bin/podshelf
#   /usr/share/APPLaunch/applications/podshelf.desktop
#   /usr/share/APPLaunch/share/images/podshelf.png
#   /usr/share/podshelf/fonts/
set(PODSHELF_MAINTAINER "Osama (Moo93egy) <Moo93egy@users.noreply.github.com>"
    CACHE STRING "Maintainer field of the .deb")

install(TARGETS podshelf RUNTIME DESTINATION share/APPLaunch/bin COMPONENT podshelf)
install(FILES "${PROJECT_SOURCE_DIR}/packaging/podshelf.desktop" DESTINATION share/APPLaunch/applications COMPONENT podshelf)
install(FILES "${PROJECT_SOURCE_DIR}/assets/images/podshelf.png" DESTINATION share/APPLaunch/share/images COMPONENT podshelf)
install(DIRECTORY "${PROJECT_SOURCE_DIR}/assets/fonts/" DESTINATION share/podshelf/fonts COMPONENT podshelf)
install(FILES "${PROJECT_SOURCE_DIR}/LICENSE" DESTINATION share/doc/podshelf RENAME copyright COMPONENT podshelf)
install(FILES "${PROJECT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md" DESTINATION share/doc/podshelf COMPONENT podshelf)

set(CPACK_GENERATOR "DEB")
set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
set(CPACK_PACKAGE_NAME "podshelf")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_CONTACT "${PODSHELF_MAINTAINER}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Podcasts and Audiobookshelf player for the Cardputer Zero")
set(CPACK_PACKAGE_DESCRIPTION "Subscribe to podcasts and listen to your Audiobookshelf library on the M5Stack Cardputer Zero.")
set(CPACK_STRIP_FILES TRUE)
set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE "arm64")
set(CPACK_DEBIAN_PACKAGE_SECTION "sound")
set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "https://github.com/Moo93egy/cardputer-zero-apps")
set(CPACK_DEB_COMPONENT_INSTALL ON)
set(CPACK_COMPONENTS_ALL podshelf)
set(CPACK_DEBIAN_PODSHELF_PACKAGE_NAME "podshelf")
set(CPACK_DEBIAN_PODSHELF_PACKAGE_SHLIBDEPS ON)
# mpv plays the audio; it is a program the app starts, so dpkg-shlibdeps cannot find it.
set(CPACK_DEBIAN_PODSHELF_PACKAGE_DEPENDS "mpv")
set(CPACK_DEBIAN_PODSHELF_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_CONTROL_STRICT_PERMISSION TRUE)
include(CPack)
