# Installed applications: desktop entries, the XDG menu, icons and launching.
# Qt only, so that the preference applications can use it too.
qt_add_library(bqs_applications STATIC
    ApplicationEntry.hpp
    ApplicationIcon.cpp
    ApplicationIcon.hpp
    ApplicationLauncher.cpp
    ApplicationLauncher.hpp
    ApplicationRegistry.cpp
    ApplicationRegistry.hpp
    DesktopEntry.cpp
    DesktopEntry.hpp
    DesktopMenu.cpp
    DesktopMenu.hpp
)
add_library(BQS::Applications ALIAS bqs_applications)

target_include_directories(bqs_applications
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}>
)

target_link_libraries(bqs_applications
    PUBLIC
        Qt6::Core
        Qt6::Gui
        Qt6::Concurrent
)
