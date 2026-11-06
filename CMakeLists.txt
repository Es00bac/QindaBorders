# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.24)

# AGENT-NOTE: this version, the Portage ebuild version, and the git tag move
# together; the ebuild pins the commit it builds.
project(qindaborders
    VERSION 0.1.0
    DESCRIPTION "QindaBorders - share one keyboard and mouse between QindaQt machines"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(GNUInstallDirs)
include(CTest)

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Network DBus)
find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBEI REQUIRED IMPORTED_TARGET libei-1.0)

# Pure values (geometry, wire protocol, config, virtual-device capability
# tables): no D-Bus, no devices, so every mapping and codec rule is unit tested.
add_library(qindaborders_core STATIC
    src/core/config.cpp src/core/config.h
    src/core/devicecaps.cpp src/core/devicecaps.h
    src/core/geometry.cpp src/core/geometry.h
    src/core/protocol.cpp src/core/protocol.h)
target_include_directories(qindaborders_core PUBLIC src/core)
target_link_libraries(qindaborders_core PUBLIC Qt6::Core)
target_compile_definitions(qindaborders_core PUBLIC QINDABORDERS_VERSION="${PROJECT_VERSION}")

# Platform integration: network link, portal capture, libei, uinput, bus.
add_library(qindaborders_service STATIC
    src/service/bordersbus.cpp src/service/bordersbus.h
    src/service/controller.cpp src/service/controller.h
    src/service/eireceiver.cpp src/service/eireceiver.h
    src/service/injector.cpp src/service/injector.h
    src/service/outputs.cpp src/service/outputs.h
    src/service/peerlink.cpp src/service/peerlink.h
    src/service/portalcapture.cpp src/service/portalcapture.h)
target_include_directories(qindaborders_service PUBLIC src/service)
target_link_libraries(qindaborders_service PUBLIC qindaborders_core Qt6::Network Qt6::DBus PkgConfig::LIBEI)

add_executable(qindabordersd src/main.cpp)
target_link_libraries(qindabordersd PRIVATE qindaborders_service)
install(TARGETS qindabordersd RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

configure_file(data/qindabordersd.service.in qindabordersd.service @ONLY)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/qindabordersd.service
    DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/systemd/user)
install(FILES docs/borders1.md docs/design.md README.md
    DESTINATION ${CMAKE_INSTALL_DOCDIR})

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
