# Install layout (what the APPLaunch launcher expects) and Debian package for the Cardputer Zero.
# Build it with scripts/build-deb.sh.
install(TARGETS cardping RUNTIME DESTINATION share/APPLaunch/bin)
install(FILES "${PROJECT_SOURCE_DIR}/packaging/cardping.desktop" DESTINATION share/APPLaunch/applications)
install(FILES "${PROJECT_SOURCE_DIR}/assets/images/cardping.png" DESTINATION share/APPLaunch/share/images)
install(FILES "${PROJECT_SOURCE_DIR}/LICENSE" DESTINATION share/doc/cardping RENAME copyright)
install(FILES "${PROJECT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md" DESTINATION share/doc/cardping)

set(CPACK_GENERATOR "DEB")
set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
set(CPACK_PACKAGE_NAME "cardping")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_CONTACT "Moo93egy <218486756+Moo93egy@users.noreply.github.com>")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "CardPing: ping pong over Wi-Fi or against the computer")
set(CPACK_PACKAGE_DESCRIPTION
    "Ping pong for two devices on the same network: Cardputer Zero against Cardputer Zero, or against a Cardputer or Cardputer ADV running CardPing_Multi. Solo mode against the computer.")
set(CPACK_STRIP_FILES TRUE)
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE "arm64")
set(CPACK_DEBIAN_PACKAGE_SECTION "games")
set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "https://github.com/Moo93egy/cardputer-zero-apps")
# Cross builds cannot run dpkg-shlibdeps; the C++ runtime is linked in, so only libc is needed.
set(CPACK_DEBIAN_PACKAGE_DEPENDS "libc6 (>= 2.38)")
set(CPACK_DEBIAN_PACKAGE_CONTROL_STRICT_PERMISSION TRUE)
include(CPack)
