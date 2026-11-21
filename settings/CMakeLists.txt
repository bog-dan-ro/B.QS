# What B.QS and its preference applications share: the settings they read and
# write, and the session-bus interface between them. Qt Core/Gui only - the
# preference applications must not link the compositor.
qt_add_library(bqs_settings STATIC
    DeskbarSettings.cpp
    DeskbarSettings.hpp
    DesktopSettings.cpp
    DesktopSettings.hpp
    ScreenSettings.cpp
    ScreenSettings.hpp
    SettingsBus.hpp
)
add_library(BQS::Settings ALIAS bqs_settings)

target_include_directories(bqs_settings
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}>
)

target_link_libraries(bqs_settings
    PUBLIC
        BQS::Decorations
        Qt6::Core
        Qt6::Gui
)
