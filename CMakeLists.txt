cmake_minimum_required(VERSION 3.25...4.3.4)

project(BQS
    VERSION 0.1.0
    DESCRIPTION "BeOS-inspired Qt Wayland shell/compositor"
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Qt6 6.10 REQUIRED COMPONENTS
    Core
    Gui
    OpenGL
    WaylandCompositor
    Widgets
)
qt_standard_project_setup(REQUIRES 6.10)

qt_add_executable(bqs
    main.cpp
    compositor/Compositor.cpp
    compositor/Compositor.hpp
    compositor/SurfaceView.cpp
    compositor/SurfaceView.hpp
    decorations/BeDecoration.cpp
    decorations/BeDecoration.hpp
    decorations/BeLook.cpp
    decorations/BeLook.hpp
    platform/BufferAge.cpp
    platform/BufferAge.hpp
    platform/backend/NestedWindow.cpp
    platform/backend/NestedWindow.hpp
    renderer/Gl13Renderer.cpp
    renderer/Gl13Renderer.hpp
    renderer/RendererCaps.hpp
    shell/Deskbar.cpp
    shell/Deskbar.hpp
    shell/MenuView.cpp
    shell/MenuView.hpp
    shell/Session.cpp
    shell/Session.hpp
    shell/Shell.cpp
    shell/Shell.hpp
    shell/ShellWidget.cpp
    shell/ShellWidget.hpp
    wm/Window.cpp
    wm/Window.hpp
    wm/WindowManager.cpp
    wm/WindowManager.hpp
)

qt_add_resources(bqs "bqsshell"
    PREFIX "/bqs"
    BASE shell/resources
    FILES shell/resources/bqs-logo.png
)

target_include_directories(bqs
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(bqs
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::OpenGL
        Qt6::WaylandCompositor
        Qt6::Widgets
)

option(BQS_BUILD_STYLE "Build the experimental BQSStyle plugin" OFF)
option(BQS_BUILD_STYLE_GALLERY "Build the BQSStyle visual test application" OFF)

if(BQS_BUILD_STYLE OR BQS_BUILD_STYLE_GALLERY)
    set(BQS_QT_PLUGIN_INSTALL_DIR "${CMAKE_INSTALL_LIBDIR}/qt6/plugins"
        CACHE STRING "Install directory for B.QS Qt plugins, relative to CMAKE_INSTALL_PREFIX")
    add_subdirectory(style)
endif()

if(BQS_BUILD_STYLE_GALLERY)
    add_subdirectory(tools/stylegallery)
endif()
