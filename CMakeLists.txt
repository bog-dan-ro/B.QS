cmake_minimum_required(VERSION 3.31)

project(BQS
    VERSION 0.1.0
    DESCRIPTION "BeOS-inspired Qt Wayland shell/compositor"
    # C as well as C++: wayland-scanner emits the protocol marshalling in C.
    LANGUAGES C CXX
)

include(GNUInstallDirs)
include(CTest)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Qt6 6.10 REQUIRED COMPONENTS
    Concurrent
    Core
    DBus
    Gui
    OpenGL
    WaylandCompositor
    Widgets
)
if(BUILD_TESTING)
    find_package(Qt6 6.10 REQUIRED COMPONENTS Test)
endif()
# Accelerated client buffers need a client buffer integration of our own, which
# lives in Qt's private compositor API. See compositor/DmabufClientBuffer.hpp.
find_package(Qt6 6.10 REQUIRED COMPONENTS WaylandCompositorPrivate)
find_package(PkgConfig REQUIRED)
pkg_check_modules(WaylandServer REQUIRED IMPORTED_TARGET wayland-server)
pkg_check_modules(Egl REQUIRED IMPORTED_TARGET egl)
# The renderer calls OpenGL 1.1 entry points directly; see renderer/Gl13Renderer.
find_package(OpenGL REQUIRED COMPONENTS OpenGL)
pkg_check_modules(Libdrm REQUIRED IMPORTED_TARGET libdrm)
# The DRM/KMS backend renders into a GBM surface; see platform/backend/KmsBackend.
pkg_check_modules(Gbm REQUIRED IMPORTED_TARGET gbm)
# ... and reads the input devices itself, since there is no X server to do it.
pkg_check_modules(Libinput REQUIRED IMPORTED_TARGET libinput libudev)
# ... and takes its seat - the card, the evdev nodes and the VT - from logind,
# seatd, or libseat's builtin backend; see platform/SeatSession.hpp.
pkg_check_modules(Libseat REQUIRED IMPORTED_TARGET libseat)
# XWayland support: B.QS is the X window manager inside it.
pkg_check_modules(Xcb REQUIRED IMPORTED_TARGET xcb xcb-composite xcb-icccm)
pkg_get_variable(WAYLAND_PROTOCOLS_DIR wayland-protocols pkgdatadir)
qt_standard_project_setup(REQUIRES 6.10)

qt_add_executable(bqs
    main.cpp
    compositor/Compositor.cpp
    compositor/Compositor.hpp
    compositor/DmabufClientBuffer.cpp
    compositor/DmabufClientBuffer.hpp
    compositor/DmabufIntegrationPlugin.cpp
    compositor/DmabufIntegrationPlugin.hpp
    compositor/LinuxDmabuf.cpp
    compositor/LinuxDmabuf.hpp
    compositor/SurfaceView.cpp
    compositor/SurfaceView.hpp
    compositor/XWaylandManager.cpp
    compositor/XWaylandManager.hpp
    compositor/XdgShellSurface.cpp
    compositor/XdgShellSurface.hpp
    compositor/XdgToplevelDrag.cpp
    compositor/XdgToplevelDrag.hpp
    compositor/bqs-dmabuf.json
    decorations/BeDecoration.cpp
    decorations/BeDecoration.hpp
    decorations/BeLook.cpp
    decorations/BeLook.hpp
    platform/BufferAge.cpp
    platform/BufferAge.hpp
    platform/CursorTheme.cpp
    platform/CursorTheme.hpp
    platform/DmabufImport.cpp
    platform/DmabufImport.hpp
    platform/SeatSession.cpp
    platform/SeatSession.hpp
    platform/XWaylandServer.cpp
    platform/XWaylandServer.hpp
    platform/backend/KmsBackend.cpp
    platform/backend/KmsBackend.hpp
    platform/backend/NestedWindow.cpp
    platform/backend/NestedWindow.hpp
    platform/input/LibinputSeat.cpp
    platform/input/LibinputSeat.hpp
    renderer/DrawPrimitives.hpp
    renderer/Gl13Renderer.cpp
    renderer/Gl13Renderer.hpp
    renderer/RendererCaps.hpp
    shell/MenuView.cpp
    shell/MenuView.hpp
    shell/menu/LauncherDelegates.cpp
    shell/menu/LauncherDelegates.hpp
    shell/menu/LauncherView.cpp
    shell/menu/LauncherView.hpp
    shell/menu/PopupMenuView.cpp
    shell/menu/PopupMenuView.hpp
    shell/Session.cpp
    shell/Session.hpp
    shell/Shell.cpp
    shell/Shell.hpp
    shell/ShellWidget.cpp
    shell/ShellWidget.hpp
    shell/ToolTipView.cpp
    shell/ToolTipView.hpp
    shell/applications/ApplicationEntry.hpp
    shell/applications/ApplicationIcon.cpp
    shell/applications/ApplicationIcon.hpp
    shell/applications/ApplicationLauncher.cpp
    shell/applications/ApplicationLauncher.hpp
    shell/applications/ApplicationRegistry.cpp
    shell/applications/ApplicationRegistry.hpp
    shell/applications/DesktopEntry.cpp
    shell/applications/DesktopEntry.hpp
    shell/applications/DesktopMenu.cpp
    shell/applications/DesktopMenu.hpp
    shell/deskbar/Deskbar.cpp
    shell/deskbar/Deskbar.hpp
    shell/deskbar/DeskbarButton.cpp
    shell/deskbar/DeskbarButton.hpp
    shell/deskbar/RunningAppWidget.cpp
    shell/deskbar/RunningAppWidget.hpp
    shell/deskbar/RunningAppsArea.cpp
    shell/deskbar/RunningAppsArea.hpp
    shell/deskbar/TrayLayout.cpp
    shell/deskbar/TrayLayout.hpp
    shell/deskbar/TrayWidget.cpp
    shell/deskbar/TrayWidget.hpp
    shell/deskbar/status/StatusAreaWidget.cpp
    shell/deskbar/status/StatusAreaWidget.hpp
    shell/deskbar/status/StatusNotifierWidget.cpp
    shell/deskbar/status/StatusNotifierWidget.hpp
    shell/statusnotifier/DBusMenuModel.cpp
    shell/statusnotifier/DBusMenuModel.hpp
    shell/statusnotifier/StatusNotifierHost.cpp
    shell/statusnotifier/StatusNotifierHost.hpp
    shell/statusnotifier/StatusNotifierItemProxy.cpp
    shell/statusnotifier/StatusNotifierItemProxy.hpp
    shell/statusnotifier/StatusNotifierManager.cpp
    shell/statusnotifier/StatusNotifierManager.hpp
    shell/statusnotifier/StatusNotifierTypes.cpp
    shell/statusnotifier/StatusNotifierTypes.hpp
    shell/statusnotifier/StatusNotifierWatcher.cpp
    shell/statusnotifier/StatusNotifierWatcher.hpp
    wm/ShellSurface.hpp
    wm/Window.cpp
    wm/Window.hpp
    wm/WindowManager.cpp
    wm/WindowManager.hpp
)

qt_generate_wayland_protocol_server_sources(bqs
    FILES
        "${WAYLAND_PROTOCOLS_DIR}/stable/linux-dmabuf/linux-dmabuf-v1.xml"
        "${WAYLAND_PROTOCOLS_DIR}/staging/xdg-toplevel-drag/xdg-toplevel-drag-v1.xml"
        "${WAYLAND_PROTOCOLS_DIR}/stable/xdg-shell/xdg-shell.xml"
)

qt_add_resources(bqs "bqsshell"
    PREFIX "/bqs"
    BASE shell/resources
    FILES
        shell/resources/bqs-logo.png
        # Haiku's own cursors; see shell/resources/cursors/README.md.
        shell/resources/cursors/Pointer.png
        shell/resources/cursors/ResizeEastWest.png
        shell/resources/cursors/ResizeNorthSouth.png
        shell/resources/cursors/ResizeNorthEastSouthWest.png
        shell/resources/cursors/ResizeNorthWestSouthEast.png
)

target_include_directories(bqs
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/compositor
)

# The dma-buf client buffer integration registers itself as a static Qt plugin
# inside this executable; see compositor/DmabufIntegrationPlugin.hpp.
target_compile_definitions(bqs PRIVATE QT_STATICPLUGIN)

# Optional development uAPI. Ordinary builds retain GL composition, and old
# Wildcat headers compile without the experimental presentation path.
pkg_check_modules(WildcatDrm QUIET xvr-1200-drm)
find_path(BQS_WILDCAT_INCLUDE_DIR
    NAMES wildcat_drm.h
    HINTS ${WildcatDrm_INCLUDE_DIRS} ${Libdrm_INCLUDE_DIRS}
    PATH_SUFFIXES xvr-1200
)
if(BQS_WILDCAT_INCLUDE_DIR)
    message(STATUS "Wildcat presentation headers: ${BQS_WILDCAT_INCLUDE_DIR}")
    set_source_files_properties(platform/backend/KmsBackend.cpp PROPERTIES
        INCLUDE_DIRECTORIES "${BQS_WILDCAT_INCLUDE_DIR}"
        COMPILE_DEFINITIONS BQS_HAVE_WILDCAT_DRM=1
    )
else()
    message(STATUS "Wildcat presentation headers not found; GL composition only")
endif()

target_link_libraries(bqs
    PRIVATE
        Qt6::Core
        Qt6::Concurrent
        Qt6::DBus
        Qt6::Gui
        Qt6::OpenGL
        Qt6::WaylandCompositor
        Qt6::WaylandCompositorPrivate
        Qt6::Widgets
        OpenGL::GL
        PkgConfig::Egl
        PkgConfig::Gbm
        PkgConfig::Libinput
        PkgConfig::Libseat
        PkgConfig::Libdrm
        PkgConfig::WaylandServer
        PkgConfig::Xcb
)

install(TARGETS bqs
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
)
install(PROGRAMS startbqs
    DESTINATION "${CMAKE_INSTALL_BINDIR}"
)

option(BQS_BUILD_STYLE "Build the BQSStyle library and Qt Widgets style plugin" ON)
option(BQS_BUILD_STYLE_GALLERY "Build the BQSStyle visual test application" OFF)

if(BQS_BUILD_STYLE OR BQS_BUILD_STYLE_GALLERY)
    set(BQS_QT_PLUGIN_INSTALL_DIR "${CMAKE_INSTALL_LIBDIR}/qt6/plugins"
        CACHE STRING "Install directory for B.QS Qt plugins, relative to CMAKE_INSTALL_PREFIX")
    get_filename_component(BQS_QT_PLUGIN_INSTALL_PATH "${BQS_QT_PLUGIN_INSTALL_DIR}"
        ABSOLUTE BASE_DIR "${CMAKE_INSTALL_PREFIX}")
    add_subdirectory(style)
    target_link_libraries(bqs PRIVATE BQS::Style)
    target_compile_definitions(bqs PRIVATE
        BQS_HAVE_STYLE
        BQS_STYLE_PLUGIN_BUILD_PATH="${CMAKE_BINARY_DIR}/plugins"
        BQS_STYLE_PLUGIN_INSTALL_PATH="${BQS_QT_PLUGIN_INSTALL_PATH}"
    )
endif()

if(BQS_BUILD_STYLE_GALLERY)
    add_subdirectory(tools/stylegallery)
endif()

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
