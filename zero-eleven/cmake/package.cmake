# Install layout (what the APPLaunch launcher expects) and Debian package for the Cardputer Zero.
# Build it with scripts/build-deb.sh.
install(TARGETS zeroeleven RUNTIME DESTINATION share/APPLaunch/bin)
install(FILES "${PROJECT_SOURCE_DIR}/packaging/zeroeleven.desktop" DESTINATION share/APPLaunch/applications)
install(FILES "${PROJECT_SOURCE_DIR}/assets/images/zeroeleven.png" DESTINATION share/APPLaunch/share/images)
install(FILES "${PROJECT_SOURCE_DIR}/LICENSE" DESTINATION share/doc/zeroeleven RENAME copyright)
install(FILES "${PROJECT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md" DESTINATION share/doc/zeroeleven)

set(CPACK_GENERATOR "DEB")
set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
set(CPACK_PACKAGE_NAME "zeroeleven")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_CONTACT "Moo93egy <218486756+Moo93egy@users.noreply.github.com>")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Zero Eleven: 11-a-side football in 3D")
set(CPACK_PACKAGE_DESCRIPTION
    "Football for the Cardputer Zero, drawn on its 3D chip at 60 frames per second: 36 national teams with formations, tactics and substitutions, against the computer or another Zero over Wi-Fi, with game controllers and an HDMI monitor.")
set(CPACK_STRIP_FILES TRUE)
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE "arm64")
set(CPACK_DEBIAN_PACKAGE_SECTION "games")
set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "https://github.com/Moo93egy/cardputer-zero-apps")
# Cross builds cannot run dpkg-shlibdeps. The C++ runtime is linked in; the 3D and sound libraries are loaded at run time.
set(CPACK_DEBIAN_PACKAGE_DEPENDS "libc6 (>= 2.38), libegl1, libgles2, libgbm1, libgl1-mesa-dri")
set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "libasound2t64 | libasound2, libpulse0")
set(CPACK_DEBIAN_PACKAGE_CONTROL_STRICT_PERMISSION TRUE)
include(CPack)
