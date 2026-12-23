cmake_minimum_required(VERSION 3.31)

project(BQS
    VERSION 0.1.0
    DESCRIPTION "BeOS-inspired Qt Wayland shell/compositor"
    # C as well as C++: wayland-scanner emits the protocol marshalling in C.
    LANGUAGES C CXX
)

include(GNUInstallDirs)
include(CTest)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(CMAKE_SYSTEM_PROCESSOR MATCHES "^sparc64")
    add_compile_options(-mcpu=ultrasparc3 -mtune=ultrasparc3)
endif()

find_package(Qt6 6.10 REQUIRED COMPONENTS
    Concurrent
    Core
    DBus
    Gui
    OpenGL
    WaylandCompositor
    Widgets
)
if(BUILD_TESTING)
    find_package(Qt6 6.10 REQUIRED COMPONENTS Test)
endif()
# Accelerated client buffers need a client buffer integration of our own, which
# lives in Qt's private compositor API. See compositor/DmabufClientBuffer.hpp.
find_package(Qt6 6.10 REQUIRED COMPONENTS WaylandCompositorPrivate)

find_package(PkgConfig REQUIRED)
pkg_check_modules(WaylandServer REQUIRED IMPORTED_TARGET wayland-server)
pkg_check_modules(Egl REQUIRED IMPORTED_TARGET egl)
# The renderer calls OpenGL 1.1 entry points directly; see renderer/Gl13Renderer.
find_package(OpenGL REQUIRED COMPONENTS OpenGL)
pkg_check_modules(Libdrm REQUIRED IMPORTED_TARGET libdrm)
# The DRM/KMS backend renders into a GBM surface; see platform/backend/KmsBackend.
pkg_check_modules(Gbm REQUIRED IMPORTED_TARGET gbm)
# ... and reads the input devices itself, since there is no X server to do it.
pkg_check_modules(Libinput REQUIRED IMPORTED_TARGET libinput libudev)
# ... and translates those keys through the seat's xkb state for the shell.
pkg_check_modules(Xkbcommon REQUIRED IMPORTED_TARGET xkbcommon)
# ... and takes its seat - the card, the evdev nodes and the VT - from logind,
# seatd, or libseat's builtin backend; see platform/SeatSession.hpp.
pkg_check_modules(Libseat REQUIRED IMPORTED_TARGET libseat)
# XWayland support: B.QS is the X window manager inside it.
pkg_check_modules(Xcb REQUIRED IMPORTED_TARGET xcb xcb-composite xcb-icccm xcb-xfixes)
pkg_get_variable(WAYLAND_PROTOCOLS_DIR wayland-protocols pkgdatadir)
pkg_check_modules(PulseAudio QUIET IMPORTED_TARGET libpulse libpulse-mainloop-glib)
if(NOT TARGET PkgConfig::PulseAudio)
    message(WARNING "PulseAudio client libraries (libpulse, libpulse-mainloop-glib) not found. B.QS will build with mock audio backend.")
endif()

# B.Secret (optional): its library BSecret::Session runs bsecret-core and says what its prompts are; B.QS
# draws them. From an installed bsecret-dev, or a B.Secret build tree with -DBSecret_DIR=<B.Secret build dir>.
find_package(BSecret CONFIG QUIET)
if(TARGET BSecret::Session)
    message(STATUS "B.Secret prompts: on (core ${BSecret_CORE})")
elseif(BSecret_FOUND)
    message(WARNING "B.Secret prompts: off (${BSecret_DIR} is too old: it has no BSecret::Session)")
else()
    message(STATUS "B.Secret prompts: off (no BSecret package)")
endif()

qt_standard_project_setup(REQUIRES 6.10)

# Optional development uAPI. Ordinary builds retain GL composition, and old
# Wildcat headers compile without the experimental presentation path.
pkg_check_modules(WildcatDrm QUIET xvr-1200-drm)
find_path(BQS_WILDCAT_INCLUDE_DIR
    NAMES wildcat_drm.h
    HINTS ${WildcatDrm_INCLUDE_DIRS} ${Libdrm_INCLUDE_DIRS}
    PATH_SUFFIXES xvr-1200
)
if(BQS_WILDCAT_INCLUDE_DIR)
    message(STATUS "Wildcat presentation headers: ${BQS_WILDCAT_INCLUDE_DIR}")
else()
    message(STATUS "Wildcat presentation headers not found; GL composition only")
endif()

add_subdirectory(platform)
add_subdirectory(decorations)
add_subdirectory(settings)
add_subdirectory(compositor)
add_subdirectory(wm)
add_subdirectory(shell)
add_subdirectory(renderer)

qt_add_executable(bqs
    main.cpp
)

target_include_directories(bqs
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
)

# The dma-buf client buffer integration registers itself as a static Qt plugin
# inside this executable; see compositor/DmabufIntegrationPlugin.hpp.
target_compile_definitions(bqs PRIVATE QT_STATICPLUGIN)

target_link_libraries(bqs
    PRIVATE
        BQS::Backends
        BQS::Compositor
)

install(TARGETS bqs
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
)
# startbqs starts the session's bus with B.Secret's config when the BSecret package was found: the
# Secret Service name stays B.Secret's and nothing can monitor the bus (B.Secret docs/secret-service.md).
set(BQS_SESSION_BUS_CONFIG "")
if(TARGET BSecret::Session AND BSecret_SESSION_BUS_CONFIG)
    set(BQS_SESSION_BUS_CONFIG "${BSecret_SESSION_BUS_CONFIG}")
endif()
configure_file(startbqs "${CMAKE_CURRENT_BINARY_DIR}/startbqs" @ONLY)
install(PROGRAMS "${CMAKE_CURRENT_BINARY_DIR}/startbqs"
    DESTINATION "${CMAKE_INSTALL_BINDIR}"
)

option(BQS_BUILD_STYLE "Build the BQSStyle library and Qt Widgets style plugin" ON)
option(BQS_BUILD_STYLE_GALLERY "Build the BQSStyle visual test application" OFF)

if(BQS_BUILD_STYLE OR BQS_BUILD_STYLE_GALLERY)
    set(BQS_QT_PLUGIN_INSTALL_DIR "${CMAKE_INSTALL_LIBDIR}/qt6/plugins"
        CACHE STRING "Install directory for B.QS Qt plugins, relative to CMAKE_INSTALL_PREFIX")
    get_filename_component(BQS_QT_PLUGIN_INSTALL_PATH "${BQS_QT_PLUGIN_INSTALL_DIR}"
        ABSOLUTE BASE_DIR "${CMAKE_INSTALL_PREFIX}")
    add_subdirectory(style)
    target_link_libraries(bqs PRIVATE BQS::Style)
    target_compile_definitions(bqs PRIVATE
        BQS_HAVE_STYLE
        BQS_STYLE_PLUGIN_BUILD_PATH="${CMAKE_BINARY_DIR}/plugins"
        BQS_STYLE_PLUGIN_INSTALL_PATH="${BQS_QT_PLUGIN_INSTALL_PATH}"
    )
endif()

if(BQS_BUILD_STYLE_GALLERY)
    add_subdirectory(tools/stylegallery)
endif()

# The preference applications: Desktop and Displays. After the style, which
# they link when it is built.
add_subdirectory(apps)

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
