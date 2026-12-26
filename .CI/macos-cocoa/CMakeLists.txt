# SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
# SPDX-License-Identifier: MIT

cmake_minimum_required(VERSION 3.21)
project(MuggyRinoCocoa VERSION 6.9.3 LANGUAGES C CXX OBJCXX)

find_package(Qt6 6.9.3 EXACT REQUIRED COMPONENTS Core Gui CorePrivate GuiPrivate)
find_package(Qt6BuildInternals REQUIRED)
qt_build_repo_begin()

foreach(framework Foundation AppKit Carbon CoreServices CoreVideo IOKit
                  IOSurface Metal QuartzCore UniformTypeIdentifiers)
    find_library(FW${framework} ${framework} REQUIRED)
endforeach()

add_subdirectory("${QTBASE_SOURCE_DIR}/src/plugins/platforms/cocoa" cocoa)
set_target_properties(MuggyRinoCocoaIntegrationPlugin PROPERTIES
    BUILD_WITH_INSTALL_RPATH ON
    INSTALL_RPATH "@loader_path/../../Frameworks"
)
