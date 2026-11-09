qt_add_library(bqs_platform STATIC
    BufferAge.cpp
    BufferAge.hpp
    CursorTheme.cpp
    CursorTheme.hpp
    DmabufImport.cpp
    DmabufImport.hpp
    DisplayManager.cpp
    DisplayManager.hpp
    SeatSession.cpp
    SeatSession.hpp
    XWaylandServer.cpp
    XWaylandServer.hpp
)
add_library(BQS::Platform ALIAS bqs_platform)

target_include_directories(bqs_platform
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}>
)

target_link_libraries(bqs_platform
    PUBLIC
        Qt6::Core
        Qt6::Gui
        Qt6::WaylandCompositor
        PkgConfig::Egl
        PkgConfig::Libdrm
        PkgConfig::Libseat
        PkgConfig::Xcb
)

qt_add_library(bqs_backends STATIC
    backend/KmsBackend.cpp
    backend/KmsBackend.hpp
    backend/DrmDesktop.cpp
    backend/DrmDesktop.hpp
    backend/DrmMode.hpp
    backend/NestedWindow.cpp
    backend/NestedWindow.hpp
    input/LibinputSeat.cpp
    input/LibinputSeat.hpp
)
add_library(BQS::Backends ALIAS bqs_backends)

if(BQS_WILDCAT_INCLUDE_DIR)
    set_source_files_properties(backend/KmsBackend.cpp PROPERTIES
        INCLUDE_DIRECTORIES "${BQS_WILDCAT_INCLUDE_DIR}"
        COMPILE_DEFINITIONS BQS_HAVE_WILDCAT_DRM=1
    )
endif()

target_include_directories(bqs_backends
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}>
)

target_link_libraries(bqs_backends
    PUBLIC
        BQS::Platform
        bqs_compositor
        bqs_renderer
        Qt6::Core
        Qt6::Gui
        Qt6::OpenGL
        OpenGL::GL
        PkgConfig::Egl
        PkgConfig::Gbm
        PkgConfig::Libdrm
        PkgConfig::Libinput
        PkgConfig::Libseat
        PkgConfig::Xcb
)
