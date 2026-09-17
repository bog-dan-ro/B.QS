cmake_minimum_required(VERSION 3.25...4.3.4)

project(BQS
    VERSION 0.1.0
    DESCRIPTION "BeOS-inspired Qt Wayland shell/compositor"
    LANGUAGES CXX
)

include(GNUInstallDirs)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 6.10 REQUIRED COMPONENTS Widgets)

option(BQS_BUILD_STYLE_GALLERY "Build the BQSStyle visual test application" ON)
set(BQS_QT_PLUGIN_INSTALL_DIR "${CMAKE_INSTALL_LIBDIR}/qt6/plugins"
    CACHE STRING "Install directory for B.QS Qt plugins, relative to CMAKE_INSTALL_PREFIX")

add_subdirectory(style)

if(BQS_BUILD_STYLE_GALLERY)
    add_subdirectory(tools/stylegallery)
endif()
