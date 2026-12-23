qt_add_executable(tst_desktop
    tst_desktop.cpp
)
target_link_libraries(tst_desktop
    PRIVATE
        BQS::Shell
        BQS::Preferences
        Qt6::Test
)
add_test(NAME desktop COMMAND dbus-run-session -- $<TARGET_FILE:tst_desktop>)
set_tests_properties(desktop PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)

qt_add_executable(tst_shellservices
    tst_shellservices.cpp
)

target_include_directories(tst_shellservices
    PRIVATE
        ${PROJECT_SOURCE_DIR}
)

target_link_libraries(tst_shellservices
    PRIVATE
        BQS::Shell
        BQS::Wm
        Qt6::Test
)

add_test(
    NAME shellservices
    COMMAND dbus-run-session -- $<TARGET_FILE:tst_shellservices>
)
set_tests_properties(shellservices PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)

qt_add_executable(tst_displays
    tst_displays.cpp
)
target_link_libraries(tst_displays
    PRIVATE
        BQS::Shell
        BQS::Wm
        BQS::Preferences
        Qt6::Test
)
add_test(NAME displays COMMAND dbus-run-session -- $<TARGET_FILE:tst_displays>)
set_tests_properties(displays PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)

if(TARGET BQS::Style)
    qt_add_executable(tst_style
        tst_style.cpp
    )
    target_link_libraries(tst_style
        PRIVATE
            BQS::Style
            Qt6::Test
    )
    add_test(NAME style COMMAND tst_style)
    set_tests_properties(style PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    )
endif()

# This integration test opens real OpenGL windows. Run it explicitly inside a
# graphical session; the ordinary headless CTest suite remains usable over SSH.
pkg_check_modules(WaylandClient REQUIRED IMPORTED_TARGET wayland-client)
pkg_get_variable(WAYLAND_PROTOCOLS_DIR wayland-protocols pkgdatadir)
pkg_get_variable(WAYLAND_SCANNER wayland-scanner wayland_scanner)
# The headers alone: the marshalling code is the compositor's own copy.
foreach(protocol IN ITEMS unstable/primary-selection/primary-selection-unstable-v1 stable/xdg-shell/xdg-shell
        stable/viewporter/viewporter)
    get_filename_component(header "${protocol}" NAME)
    string(REPLACE "-unstable-v1" "" header "${CMAKE_CURRENT_BINARY_DIR}/${header}-client-protocol.h")
    add_custom_command(OUTPUT "${header}"
        COMMAND "${WAYLAND_SCANNER}" client-header "${WAYLAND_PROTOCOLS_DIR}/${protocol}.xml" "${header}"
        VERBATIM
    )
    list(APPEND CLIENT_PROTOCOL_HEADERS "${header}")
endforeach()
# Except for viewporter, which the compositor leaves to QtWayland.
set(VIEWPORTER_CODE "${CMAKE_CURRENT_BINARY_DIR}/viewporter-protocol.c")
add_custom_command(OUTPUT "${VIEWPORTER_CODE}"
    COMMAND "${WAYLAND_SCANNER}" private-code "${WAYLAND_PROTOCOLS_DIR}/stable/viewporter/viewporter.xml" "${VIEWPORTER_CODE}"
    VERBATIM
)
qt_add_executable(tst_multidisplay
    tst_multidisplay.cpp
    ${CLIENT_PROTOCOL_HEADERS}
    "${VIEWPORTER_CODE}"
)
target_include_directories(tst_multidisplay PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_definitions(tst_multidisplay PRIVATE QT_STATICPLUGIN)
target_link_libraries(tst_multidisplay
    PRIVATE
        BQS::Backends
        PkgConfig::WaylandClient
        BQS::Preferences
        Qt6::Test
)
if(TARGET BQS::Style)
    target_link_libraries(tst_multidisplay PRIVATE BQS::Style)
    target_compile_definitions(tst_multidisplay PRIVATE BQS_HAVE_STYLE)
endif()

qt_add_executable(tst_clienttheme
    tst_clienttheme.cpp
)
target_include_directories(tst_clienttheme PRIVATE ${PROJECT_SOURCE_DIR})
target_link_libraries(tst_clienttheme
    PRIVATE
        BQS::Shell
        Qt6::Test
)
add_test(NAME clienttheme COMMAND tst_clienttheme)
set_tests_properties(clienttheme PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)

qt_add_executable(tst_helpersupervisor
    tst_helpersupervisor.cpp
)
target_include_directories(tst_helpersupervisor PRIVATE ${PROJECT_SOURCE_DIR})
target_link_libraries(tst_helpersupervisor
    PRIVATE
        BQS::Shell
        Qt6::Test
)
add_test(NAME helpersupervisor COMMAND tst_helpersupervisor)
set_tests_properties(helpersupervisor PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)

if(TARGET BQS::Polkit)
    qt_add_executable(tst_polkit
        tst_polkit.cpp
    )
    target_link_libraries(tst_polkit
        PRIVATE
            BQS::Polkit
            Qt6::Test
    )
    add_test(NAME polkit COMMAND tst_polkit)
    set_tests_properties(polkit PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    )
endif()

# B.Secret's prompts: only with B.Secret. The end-to-end case runs the bsecret-core and bsecret the
# package names (a B.Secret build tree or the installed ones).
if(TARGET BSecret::Session)
    qt_add_executable(tst_secretprompt tst_secretprompt.cpp)
    target_include_directories(tst_secretprompt PRIVATE ${PROJECT_SOURCE_DIR})
    target_link_libraries(tst_secretprompt PRIVATE BQS::Shell BQS::Wm BSecret::Prompt Qt6::Test) # the codec: a fake core
    target_compile_definitions(tst_secretprompt PRIVATE BQS_TEST_BSECRET_CORE="${BSecret_CORE}"
                                                        BQS_TEST_BSECRET_CLI="${BSecret_CLI}")
    add_test(NAME secretprompt COMMAND dbus-run-session -- $<TARGET_FILE:tst_secretprompt>)
    set_tests_properties(secretprompt PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
