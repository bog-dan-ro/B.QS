# B.QS's preference applications. Each is an ordinary Wayland client - a
# window with a tab, placed and stacked like any other - that talks to B.QS
# over the session bus (settings/SettingsBus.hpp). The UI lives in a static
# library so that tests can drive it against a fake backend.

qt_add_library(bqs_preferences STATIC
    common/PreferencesApplication.cpp
    common/PreferencesApplication.hpp
    desktop/DesktopWindow.cpp
    desktop/DesktopWindow.hpp
    desktop/DesktopBackend.cpp
    desktop/DesktopBackend.hpp
    displays/DisplaysBackend.cpp
    displays/DisplaysBackend.hpp
    displays/DisplaysWindow.cpp
    displays/DisplaysWindow.hpp
)
add_library(BQS::Preferences ALIAS bqs_preferences)

target_include_directories(bqs_preferences
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}>
)

target_link_libraries(bqs_preferences
    PUBLIC
        BQS::Applications
        BQS::Decorations
        BQS::Settings
        Qt6::Core
        Qt6::DBus
        Qt6::Gui
        Qt6::Widgets
)

if(TARGET BQS::Style)
    target_link_libraries(bqs_preferences PUBLIC BQS::Style)
    target_compile_definitions(bqs_preferences PUBLIC BQS_HAVE_STYLE)
endif()

foreach(app bqs-desktop-settings bqs-display-settings)
    qt_add_executable(${app} ${app}.cpp)
    target_link_libraries(${app} PRIVATE BQS::Preferences)
    # Beside bqs in the build tree, as they are installed: B.QS looks for
    # them in its own directory first.
    set_target_properties(${app} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
    install(TARGETS ${app} RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
    install(FILES ${app}.desktop DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
endforeach()

add_subdirectory(polkit)
