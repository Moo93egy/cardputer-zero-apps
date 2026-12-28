# Install layout and Debian package for the Cardputer Zero (the layout the APPLaunch launcher
# expects for store apps):
#   /usr/share/APPLaunch/bin/zerorouter           the app
#   /usr/share/zerorouter/zerorouterd             the router, with zerorouter-web and zerorouter-agent
#   /usr/lib/systemd/system/zerorouter.{service,socket}
#   /usr/share/APPLaunch/applications/zerorouter.desktop
#   /usr/share/APPLaunch/share/images/zerorouter.png
#   /usr/share/zerorouter/fonts/
# Build: scripts/build-deb.sh

set(ZEROROUTER_MAINTAINER "Moo93egy <218486756+Moo93egy@users.noreply.github.com>"
    CACHE STRING "Maintainer field of the .deb (the store rejects a placeholder)")

install(TARGETS zerorouter RUNTIME DESTINATION share/APPLaunch/bin COMPONENT zerorouter)
install(TARGETS zerorouterd zerorouter-web zerorouter-agent RUNTIME DESTINATION share/zerorouter COMPONENT zerorouter)
install(FILES "${PROJECT_SOURCE_DIR}/packaging/zerorouter.service" "${PROJECT_SOURCE_DIR}/packaging/zerorouter.socket"
        DESTINATION lib/systemd/system COMPONENT zerorouter)
install(PROGRAMS "${PROJECT_SOURCE_DIR}/packaging/setup-frr" DESTINATION share/zerorouter COMPONENT zerorouter)
install(FILES "${PROJECT_SOURCE_DIR}/packaging/zerorouter.desktop" DESTINATION share/APPLaunch/applications COMPONENT zerorouter)
install(FILES "${PROJECT_SOURCE_DIR}/assets/images/zerorouter.png" DESTINATION share/APPLaunch/share/images COMPONENT zerorouter)
install(DIRECTORY "${PROJECT_SOURCE_DIR}/assets/fonts/" DESTINATION share/zerorouter/fonts COMPONENT zerorouter)
install(FILES "${PROJECT_SOURCE_DIR}/LICENSE" DESTINATION share/doc/zerorouter RENAME copyright COMPONENT zerorouter)
install(FILES "${PROJECT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md" DESTINATION share/doc/zerorouter COMPONENT zerorouter)

set(CPACK_GENERATOR "DEB")
set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
set(CPACK_PACKAGE_NAME "zerorouter")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_CONTACT "${ZEROROUTER_MAINTAINER}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "ZeroRouter: router for the Ethernet ports, with a web page")
set(CPACK_PACKAGE_DESCRIPTION
    "Makes a router of the Cardputer Zero and its USB Ethernet adapters: any port can be the internet side, the others are networks of their own with DHCP, VLANs and a firewall. Port forwards, 1:1 addresses for machines, fixed routes, and OSPF, BGP or RIP through FRRouting. Managed on the screen or from a browser.")
set(CPACK_STRIP_FILES FALSE)  # keep symbols: crash reports name the functions
set(CPACK_DEB_COMPONENT_INSTALL ON)
set(CPACK_COMPONENTS_ALL zerorouter)
set(CPACK_DEBIAN_ZEROROUTER_PACKAGE_NAME "zerorouter")
set(CPACK_DEBIAN_ZEROROUTER_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE "arm64")
set(CPACK_DEBIAN_PACKAGE_SECTION "net")
set(CPACK_DEBIAN_ZEROROUTER_PACKAGE_RECOMMENDS "iw")
set(CPACK_DEBIAN_ZEROROUTER_PACKAGE_SUGGESTS "frr")
set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "https://github.com/Moo93egy/cardputer-zero-apps")
# Cross builds cannot run dpkg-shlibdeps; these are the Debian 13 package names.
set(CPACK_DEBIAN_ZEROROUTER_PACKAGE_DEPENDS
    "libc6 (>= 2.38), libstdc++6 (>= 13), libgcc-s1, libfreetype6, systemd, network-manager, dnsmasq-base, nftables, iproute2")
set(CPACK_DEBIAN_ZEROROUTER_PACKAGE_CONTROL_EXTRA
    "${PROJECT_SOURCE_DIR}/packaging/postinst;${PROJECT_SOURCE_DIR}/packaging/prerm;${PROJECT_SOURCE_DIR}/packaging/postrm")
set(CPACK_DEBIAN_PACKAGE_CONTROL_STRICT_PERMISSION TRUE)
include(CPack)
