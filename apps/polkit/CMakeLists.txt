# B.QS's polkit authentication agent: the window polkitd's requests are answered
# in, so that an action needing an administrator - udisks mounting a disk - can
# be authorized from a B.QS session. An ordinary Wayland client, like the
# preference applications beside it. The dialog links nothing from polkit and
# is tested on its own; only the listener and the executable need polkit-qt.

# The agent module's .pc names only itself; the subjects and identities are in core.
pkg_check_modules(PolkitQtAgent QUIET IMPORTED_TARGET polkit-qt6-agent-1 polkit-qt6-core-1)
if(NOT TARGET PkgConfig::PolkitQtAgent)
    message(STATUS "polkit-qt6-agent-1 not found: bqs-polkit-agent will not be built")
    return()
endif()

qt_add_library(bqs_polkit STATIC
    AuthDialog.cpp
    AuthDialog.hpp
    Listener.cpp
    Listener.hpp
)
add_library(BQS::Polkit ALIAS bqs_polkit)
target_include_directories(bqs_polkit PUBLIC $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}>)
target_link_libraries(bqs_polkit
    PUBLIC
        PkgConfig::PolkitQtAgent
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

qt_add_executable(bqs-polkit-agent ../bqs-polkit-agent.cpp)
target_link_libraries(bqs-polkit-agent
    PRIVATE
        BQS::Polkit
        BQS::Applications
        BQS::Settings
        Qt6::DBus
)
if(TARGET BQS::Style)
    target_link_libraries(bqs-polkit-agent PRIVATE BQS::Style)
    target_compile_definitions(bqs-polkit-agent PRIVATE BQS_HAVE_STYLE)
endif()
# Beside bqs in the build tree, as it is installed: B.QS looks in its own directory first.
set_target_properties(bqs-polkit-agent PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
install(TARGETS bqs-polkit-agent RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
