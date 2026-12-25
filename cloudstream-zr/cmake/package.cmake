# Install layout and Debian package for the Cardputer Zero (the layout the APPLaunch launcher
# expects for store apps):
#   /usr/share/APPLaunch/bin/cloudstream-zr, cloudstream-zr-player
#   /usr/share/APPLaunch/applications/cloudstream-zr.desktop
#   /usr/share/APPLaunch/share/images/cloudstream-zr.png
#   /usr/share/cloudstream-zr/fonts/
#   /usr/share/cloudstream-zr/runtime/lib/     the Java program that runs extensions (scripts/build-deb.sh builds it first)
# Build: cmake --build build-arm64 && (cd build-arm64 && cpack -G DEB)

set(CSZR_MAINTAINER "Moo93egy <218486756+Moo93egy@users.noreply.github.com>"
    CACHE STRING "Maintainer field of the .deb (the store rejects a placeholder)")

install(TARGETS cloudstream-zr cloudstream-zr-player RUNTIME DESTINATION share/APPLaunch/bin COMPONENT cszr)
install(FILES "${PROJECT_SOURCE_DIR}/packaging/cloudstream-zr.desktop" DESTINATION share/APPLaunch/applications COMPONENT cszr)
install(FILES "${PROJECT_SOURCE_DIR}/assets/images/cloudstream-zr.png" DESTINATION share/APPLaunch/share/images COMPONENT cszr)
install(DIRECTORY "${PROJECT_SOURCE_DIR}/assets/fonts/" DESTINATION share/cloudstream-zr/fonts COMPONENT cszr)
set(CSZR_RUNTIME_LIB "${PROJECT_SOURCE_DIR}/runtime/host/build/install/host/lib")
if(NOT EXISTS "${CSZR_RUNTIME_LIB}/host.jar")
  message(FATAL_ERROR "CloudStream ZR: the extension runtime is not built (cd runtime && gradle :host:installDist)")
endif()
install(DIRECTORY "${CSZR_RUNTIME_LIB}/" DESTINATION share/cloudstream-zr/runtime/lib COMPONENT cszr)
install(FILES "${PROJECT_SOURCE_DIR}/runtime/library/LICENSE" DESTINATION share/doc/cloudstream-zr RENAME runtime-GPL-3.0.txt COMPONENT cszr)
install(FILES "${PROJECT_SOURCE_DIR}/LICENSE" DESTINATION share/doc/cloudstream-zr RENAME copyright COMPONENT cszr)
install(FILES "${PROJECT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md" DESTINATION share/doc/cloudstream-zr COMPONENT cszr)

set(CPACK_GENERATOR "DEB")
set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
set(CPACK_PACKAGE_NAME "cloudstream-zr")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_CONTACT "${CSZR_MAINTAINER}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "CloudStream ZR (unofficial): films and series from sources you choose")
set(CPACK_PACKAGE_DESCRIPTION
    "Home rows, search, details and a library for films and series on the M5Stack Cardputer Zero screen or HDMI. Comes with public domain films; more sources through CloudStream repositories you add yourself.")
set(CPACK_STRIP_FILES FALSE)  # keep symbols: crash reports name the functions
set(CPACK_DEB_COMPONENT_INSTALL ON)
set(CPACK_COMPONENTS_ALL cszr)
set(CPACK_DEBIAN_CSZR_PACKAGE_NAME "cloudstream-zr")
set(CPACK_DEBIAN_CSZR_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE "arm64")
set(CPACK_DEBIAN_PACKAGE_SECTION "video")
set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "https://github.com/Moo93egy/cardputer-zero-apps")
# Cross builds cannot run dpkg-shlibdeps; these are the Debian 13 package names.
set(CPACK_DEBIAN_CSZR_PACKAGE_DEPENDS
    "libc6 (>= 2.38), libstdc++6 (>= 13), libgcc-s1, libmpv2, libegl1, libgles2, libgbm1, libcurl4t64 | libcurl4, libfreetype6, bubblewrap, openjdk-21-jre-headless | java21-runtime-headless")
set(CPACK_DEBIAN_CSZR_PACKAGE_CONTROL_EXTRA "${PROJECT_SOURCE_DIR}/packaging/preinst")
# The app was called ZeroStream until 0.3.1; the settings move over at the first start (src/store/config.cpp).
set(CPACK_DEBIAN_CSZR_PACKAGE_CONFLICTS "zerostream")
set(CPACK_DEBIAN_CSZR_PACKAGE_REPLACES "zerostream")
set(CPACK_DEBIAN_PACKAGE_CONTROL_STRICT_PERMISSION TRUE)
include(CPack)
