qt_add_library(bqs_renderer STATIC
    DrawPrimitives.hpp
    PixelConversion.hpp
    Gl13Renderer.cpp
    Gl13Renderer.hpp
    RendererCaps.hpp
)
add_library(BQS::Renderer ALIAS bqs_renderer)

target_include_directories(bqs_renderer
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}>
)

target_link_libraries(bqs_renderer
    PUBLIC
        BQS::SurfaceView
        BQS::Compositor
        BQS::Platform
        Qt6::Core
        Qt6::Gui
        Qt6::WaylandCompositor
        OpenGL::GL
        PkgConfig::Egl
)
