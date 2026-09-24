qt_add_library(bqs_decorations STATIC
    BeDecoration.cpp
    BeDecoration.hpp
    BeLook.cpp
    BeLook.hpp
)
add_library(BQS::Decorations ALIAS bqs_decorations)

target_include_directories(bqs_decorations
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}>
)

target_link_libraries(bqs_decorations
    PUBLIC
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)
