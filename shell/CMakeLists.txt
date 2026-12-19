add_subdirectory(applications)

qt_add_library(bqs_shell STATIC
    ClientTheme.cpp
    ClientTheme.hpp
    Desktop.cpp
    Desktop.hpp
    HelperSupervisor.cpp
    HelperSupervisor.hpp
    MenuView.cpp
    MenuView.hpp
    Session.cpp
    Session.hpp
    Shell.cpp
    Shell.hpp
    SettingsService.cpp
    SettingsService.hpp
    ShellWidget.cpp
    ShellWidget.hpp
    ToolTipView.cpp
    ToolTipView.hpp
    audio/AudioBackend.hpp
    audio/AudioIcon.cpp
    audio/AudioIcon.hpp
    audio/AudioService.cpp
    audio/AudioService.hpp
    audio/AudioTypes.hpp
    audio/MockAudioBackend.cpp
    audio/MockAudioBackend.hpp
    deskbar/AudioManagerView.cpp
    deskbar/AudioManagerView.hpp
    deskbar/Deskbar.cpp
    deskbar/Deskbar.hpp
    deskbar/NotificationManagerView.cpp
    deskbar/NotificationManagerView.hpp
    deskbar/applets/AudioApplet.cpp
    deskbar/applets/AudioApplet.hpp
    deskbar/applets/ClockApplet.cpp
    deskbar/applets/ClockApplet.hpp
    deskbar/applets/DeskbarApplet.cpp
    deskbar/applets/DeskbarApplet.hpp
    deskbar/applets/DesktopNotificationApplet.cpp
    deskbar/applets/DesktopNotificationApplet.hpp
    deskbar/applets/SystemMonitorApplet.cpp
    deskbar/applets/SystemMonitorApplet.hpp
    deskbar/DeskbarButton.cpp
    deskbar/DeskbarButton.hpp
    deskbar/RunningAppWidget.cpp
    deskbar/RunningAppWidget.hpp
    deskbar/RunningAppsArea.cpp
    deskbar/RunningAppsArea.hpp
    deskbar/TrayLayout.cpp
    deskbar/TrayLayout.hpp
    deskbar/TrayWidget.cpp
    deskbar/TrayWidget.hpp
    deskbar/status/StatusNotifierWidget.cpp
    deskbar/status/StatusNotifierWidget.hpp
    menu/LauncherDelegates.cpp
    menu/LauncherDelegates.hpp
    menu/LauncherView.cpp
    menu/LauncherView.hpp
    menu/PopupMenuView.cpp
    menu/PopupMenuView.hpp
    notifications/NotificationIcon.cpp
    notifications/NotificationIcon.hpp
    notifications/NotificationService.cpp
    notifications/NotificationService.hpp
    notifications/NotificationTypes.hpp
    statusnotifier/DBusMenuModel.cpp
    statusnotifier/DBusMenuModel.hpp
    statusnotifier/StatusNotifierHost.cpp
    statusnotifier/StatusNotifierHost.hpp
    statusnotifier/StatusNotifierItemProxy.cpp
    statusnotifier/StatusNotifierItemProxy.hpp
    statusnotifier/StatusNotifierManager.cpp
    statusnotifier/StatusNotifierManager.hpp
    statusnotifier/StatusNotifierTypes.cpp
    statusnotifier/StatusNotifierTypes.hpp
    statusnotifier/StatusNotifierWatcher.cpp
    statusnotifier/StatusNotifierWatcher.hpp
)
add_library(BQS::Shell ALIAS bqs_shell)

qt_add_resources(bqs_shell "bqsshell"
    PREFIX "/bqs"
    BASE resources
    FILES
        resources/bqs-logo.png
        # Haiku's own cursors; see resources/cursors/README.md.
        resources/cursors/Pointer.png
        resources/cursors/ResizeEastWest.png
        resources/cursors/ResizeNorthSouth.png
        resources/cursors/ResizeNorthEastSouthWest.png
        resources/cursors/ResizeNorthWestSouthEast.png
)

target_include_directories(bqs_shell
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}>
)

target_link_libraries(bqs_shell
    PUBLIC
        BQS::Applications
        BQS::Settings
        BQS::Decorations
        BQS::Wm
        BQS::Platform
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::DBus
        Qt6::Concurrent
)

if(TARGET BSecret::Prompt)
    target_sources(bqs_shell PRIVATE
        secret/SecretChannel.cpp
        secret/SecretChannel.hpp
        secret/SecretMark.cpp
        secret/SecretMark.hpp
        secret/SecretPromptView.cpp
        secret/SecretPromptView.hpp
    )
    target_link_libraries(bqs_shell PUBLIC BSecret::Prompt)
    target_compile_definitions(bqs_shell PUBLIC BQS_HAVE_BSECRET PRIVATE BQS_BSECRET_CORE="${BSecret_CORE}"
                                                                     BQS_BSECRET_ASKPASS="${BSecret_ASKPASS}")
endif()

if(TARGET PkgConfig::PulseAudio)
    target_sources(bqs_shell PRIVATE
        audio/PulseAudioBackend.cpp
        audio/PulseAudioBackend.hpp
    )
    target_link_libraries(bqs_shell PUBLIC PkgConfig::PulseAudio)
    target_compile_definitions(bqs_shell PUBLIC BQS_HAVE_PULSEAUDIO)
endif()
