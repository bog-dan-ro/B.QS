qt_add_library(bqs_wm STATIC
    ShellSurface.hpp
    Window.cpp
    Window.hpp
    WindowManager.cpp
    WindowManager.hpp
)
add_library(BQS::Wm ALIAS bqs_wm)

target_include_directories(bqs_wm
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}>
)

target_link_libraries(bqs_wm
    PUBLIC
        BQS::Decorations
        bqs_compositor
        Qt6::Core
        Qt6::Gui
        Qt6::WaylandCompositor
)
