qt_add_library(bqs_surface_view STATIC
    Subsurface.cpp
    Subsurface.hpp
    SurfaceView.cpp
    SurfaceView.hpp
)
add_library(BQS::SurfaceView ALIAS bqs_surface_view)

target_include_directories(bqs_surface_view
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}>
)

target_link_libraries(bqs_surface_view
    PUBLIC
        Qt6::Core
        Qt6::Gui
        Qt6::WaylandCompositor
    PRIVATE
        Qt6::WaylandCompositorPrivate
        PkgConfig::WaylandServer
)

qt_add_library(bqs_compositor STATIC
    Compositor.cpp
    Compositor.hpp
    DataDevice.cpp
    DataDevice.hpp
    Drag.cpp
    Drag.hpp
    FractionalScale.cpp
    FractionalScale.hpp
    DmabufClientBuffer.cpp
    DmabufClientBuffer.hpp
    DmabufIntegrationPlugin.cpp
    DmabufIntegrationPlugin.hpp
    LinuxDmabuf.cpp
    LinuxDmabuf.hpp
    PointerConstraints.cpp
    PointerConstraints.hpp
    PrimarySelection.cpp
    PrimarySelection.hpp
    SeatKeyboard.cpp
    SeatKeyboard.hpp
    Selection.cpp
    Selection.hpp
    XDrag.cpp
    XDrag.hpp
    XSelection.cpp
    XSelection.hpp
    XTransfer.cpp
    XTransfer.hpp
    XWaylandManager.cpp
    XWaylandManager.hpp
    XdgShellSurface.cpp
    XdgShellSurface.hpp
    XdgToplevelDrag.cpp
    XdgToplevelDrag.hpp
    bqs-dmabuf.json
)
add_library(BQS::Compositor ALIAS bqs_compositor)

qt_generate_wayland_protocol_server_sources(bqs_compositor
    FILES
        "${WAYLAND_PROTOCOLS_DIR}/stable/linux-dmabuf/linux-dmabuf-v1.xml"
        "${WAYLAND_PROTOCOLS_DIR}/unstable/pointer-constraints/pointer-constraints-unstable-v1.xml"
        "${WAYLAND_PROTOCOLS_DIR}/unstable/relative-pointer/relative-pointer-unstable-v1.xml"
        "${WAYLAND_PROTOCOLS_DIR}/unstable/primary-selection/primary-selection-unstable-v1.xml"
        "${WAYLAND_PROTOCOLS_DIR}/staging/xdg-toplevel-drag/xdg-toplevel-drag-v1.xml"
        "${WAYLAND_PROTOCOLS_DIR}/stable/xdg-shell/xdg-shell.xml"
        "${WAYLAND_PROTOCOLS_DIR}/staging/fractional-scale/fractional-scale-v1.xml"
)

target_include_directories(bqs_compositor
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}>
)

# The dma-buf client buffer integration registers itself as a static Qt plugin
# inside this executable; see compositor/DmabufIntegrationPlugin.hpp.
target_compile_definitions(bqs_compositor PRIVATE QT_STATICPLUGIN)

target_link_libraries(bqs_compositor
    PUBLIC
        BQS::SurfaceView
        BQS::Decorations
        BQS::Platform
        bqs_wm
        bqs_shell
        Qt6::Core
        Qt6::Gui
        Qt6::WaylandCompositor
        Qt6::WaylandCompositorPrivate
        Qt6::GuiPrivate
        PkgConfig::Xkbcommon
        PkgConfig::Libdrm
        PkgConfig::WaylandServer
        PkgConfig::Xcb
        PkgConfig::Egl
)
