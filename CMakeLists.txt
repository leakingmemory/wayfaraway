cmake_minimum_required(VERSION 3.28)

project(wayfaraway
    VERSION 0.1.5
    DESCRIPTION "Headless wlroots compositor served over RDP"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# No C++20 modules here: skip scanning every source for them.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

include(GNUInstallDirs)
find_package(PkgConfig REQUIRED)
find_package(OpenSSL 3.0 REQUIRED COMPONENTS Crypto)

pkg_check_modules(WLROOTS   REQUIRED IMPORTED_TARGET wlroots-0.20)
pkg_check_modules(WAYLAND   REQUIRED IMPORTED_TARGET wayland-server)
pkg_check_modules(XKB       REQUIRED IMPORTED_TARGET xkbcommon)
pkg_check_modules(PIXMAN    REQUIRED IMPORTED_TARGET pixman-1)
pkg_check_modules(PANGO     REQUIRED IMPORTED_TARGET pangocairo cairo)
pkg_check_modules(RSVG      REQUIRED IMPORTED_TARGET librsvg-2.0)

# PAM. Linux-PAM has a pkg-config file; OpenPAM, FreeBSD's, doesn't.
pkg_check_modules(PAM QUIET IMPORTED_TARGET pam)
add_library(wayfaraway_pam INTERFACE)
if(PAM_FOUND)
    target_link_libraries(wayfaraway_pam INTERFACE PkgConfig::PAM)
else()
    find_path(PAM_INCLUDE_DIR security/pam_appl.h)
    find_library(PAM_LIBRARY pam)
    if(NOT PAM_INCLUDE_DIR OR NOT PAM_LIBRARY)
        message(FATAL_ERROR "PAM not found")
    endif()
    target_include_directories(wayfaraway_pam INTERFACE ${PAM_INCLUDE_DIR})
    target_link_libraries(wayfaraway_pam INTERFACE ${PAM_LIBRARY})
endif()

# inotify is in libc on Linux and FreeBSD 15; older FreeBSD has libinotify.
include(CheckCXXSymbolExists)
check_cxx_symbol_exists(inotify_init1 sys/inotify.h WAYFARAWAY_LIBC_INOTIFY)
add_library(wayfaraway_inotify INTERFACE)
if(NOT WAYFARAWAY_LIBC_INOTIFY)
    pkg_check_modules(INOTIFY REQUIRED IMPORTED_TARGET libinotify)
    target_link_libraries(wayfaraway_inotify INTERFACE PkgConfig::INOTIFY)
endif()

# FreeRDP 3 with its server library and channels. Some packages (FreeBSD's,
# for one) leave the server library out; for those, a FreeRDP source tree can
# be built statically into wayfaraway instead.
option(WAYFARAWAY_BUNDLED_FREERDP "Build FreeRDP statically from WAYFARAWAY_FREERDP_SOURCE_DIR" OFF)
if(WAYFARAWAY_BUNDLED_FREERDP)
    include(cmake/BundledFreeRDP.cmake)
else()
    pkg_check_modules(FREERDP REQUIRED IMPORTED_TARGET freerdp3 freerdp-server3 winpr3)
    add_library(wayfaraway_freerdp INTERFACE)
    target_link_libraries(wayfaraway_freerdp INTERFACE PkgConfig::FREERDP)
endif()

# X11 apps through Xwayland. On by default when wlroots was built with
# Xwayland support, which its pkg-config file says (as WLR_HAS_XWAYLAND in
# <wlr/config.h> does).
pkg_get_variable(WLROOTS_HAVE_XWAYLAND wlroots-0.20 have_xwayland)
if(WLROOTS_HAVE_XWAYLAND STREQUAL "true")
    set(WAYFARAWAY_XWAYLAND_DEFAULT ON)
else()
    set(WAYFARAWAY_XWAYLAND_DEFAULT OFF)
endif()
option(WAYFARAWAY_XWAYLAND "Run X11 apps through Xwayland" ${WAYFARAWAY_XWAYLAND_DEFAULT})
if(WAYFARAWAY_XWAYLAND)
    if(NOT WLROOTS_HAVE_XWAYLAND STREQUAL "true")
        message(FATAL_ERROR "wlroots was built without Xwayland support: "
            "rebuild it with Xwayland, or configure with -DWAYFARAWAY_XWAYLAND=OFF")
    endif()
    # wlroots' Xwayland header includes these. Only their headers are used:
    # wlroots itself links the libraries.
    pkg_check_modules(XCB REQUIRED xcb xcb-icccm xcb-ewmh)
endif()

option(WAYFARAWAY_AUDIO "Bridge RDP audio and microphone through PipeWire" ON)
if(WAYFARAWAY_AUDIO)
    pkg_check_modules(PIPEWIRE IMPORTED_TARGET libpipewire-0.3)
    if(NOT PIPEWIRE_FOUND)
        message(WARNING "libpipewire-0.3 not found; building without audio")
    endif()
endif()

add_executable(wayfaraway
    src/main.cpp
    src/config.cpp
    src/server.cpp
    src/input.cpp
    src/keyboard.cpp
    src/view.cpp
    src/retro_theme.cpp
    src/desktop_entry.cpp
    src/icon_loader.cpp
    src/desktop_icons.cpp
    src/shell_view.cpp
    src/program_manager.cpp
    src/task_switcher.cpp
    src/lock_screen.cpp
    src/authenticator.cpp
    src/clipboard.cpp
    src/rdp_audio.cpp
    src/rdp_display.cpp
    src/rdp_microphone.cpp
    src/rdp_server.cpp
    src/tls_certificate.cpp
)

if(PIPEWIRE_FOUND)
    target_sources(wayfaraway PRIVATE src/pipewire.cpp src/audio_sink.cpp src/audio_source.cpp)
    target_compile_definitions(wayfaraway PRIVATE WAYFARAWAY_HAVE_PIPEWIRE)
    target_link_libraries(wayfaraway PRIVATE PkgConfig::PIPEWIRE)
endif()

if(WAYFARAWAY_XWAYLAND)
    target_sources(wayfaraway PRIVATE src/xwayland.cpp)
    target_compile_definitions(wayfaraway PRIVATE WAYFARAWAY_HAVE_XWAYLAND)
    target_include_directories(wayfaraway PRIVATE ${XCB_INCLUDE_DIRS})
endif()

target_compile_definitions(wayfaraway PRIVATE
    WLR_USE_UNSTABLE
    WAYFARAWAY_VERSION="${PROJECT_VERSION}"
    WAYFARAWAY_DEFAULT_PAM_SERVICE="wayfaraway"
)

# Warnings, for wayfaraway and its tests.
add_library(wayfaraway_warnings INTERFACE)
target_compile_options(wayfaraway_warnings INTERFACE
    -Wall -Wextra -Wpedantic
    -Wno-unused-parameter
    # wlroots/FreeRDP headers are C; silence noise they generate under C++.
    -Wno-missing-field-initializers
    -Wno-c99-extensions
)
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_compile_options(wayfaraway_warnings INTERFACE -Wno-pedantic)
endif()
target_link_libraries(wayfaraway PRIVATE wayfaraway_warnings)

# FreeBSD: only root can read the password hashes and pam_unix has no helper
# for unprivileged callers, so the lock screen checks passwords through a
# small setuid helper instead of PAM. See src/chkpwd/wayfaraway-chkpwd.c.
if(CMAKE_SYSTEM_NAME STREQUAL "FreeBSD")
    set(WAYFARAWAY_CHKPWD_DEFAULT ON)
else()
    set(WAYFARAWAY_CHKPWD_DEFAULT OFF)
endif()
option(WAYFARAWAY_CHKPWD "Check passwords with the setuid helper wayfaraway-chkpwd instead of PAM"
    ${WAYFARAWAY_CHKPWD_DEFAULT})
if(WAYFARAWAY_CHKPWD)
    enable_language(C)
    add_executable(wayfaraway-chkpwd src/chkpwd/wayfaraway-chkpwd.c)
    set_target_properties(wayfaraway-chkpwd PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)
    target_compile_options(wayfaraway-chkpwd PRIVATE -Wall -Wextra -Wpedantic)
    target_link_libraries(wayfaraway-chkpwd PRIVATE crypt)
    target_compile_definitions(wayfaraway PRIVATE
        WAYFARAWAY_CHKPWD_PATH="${CMAKE_INSTALL_FULL_LIBEXECDIR}/wayfaraway-chkpwd")
endif()

target_link_libraries(wayfaraway PRIVATE
    PkgConfig::WLROOTS
    PkgConfig::WAYLAND
    PkgConfig::XKB
    PkgConfig::PIXMAN
    PkgConfig::PANGO
    PkgConfig::RSVG
    wayfaraway_freerdp
    wayfaraway_pam
    wayfaraway_inotify
    OpenSSL::Crypto
)

# Unit tests of the parts that work without a compositor: `ctest --test-dir
# build`. The checks of frame_test, icon_grid_test and placement_test are
# static_asserts as well, so a build that succeeds has passed them.
option(WAYFARAWAY_TESTS "Build the unit tests" ON)
if(WAYFARAWAY_TESTS)
    enable_testing()
    add_executable(frame_test tests/frame_test.cpp)
    target_include_directories(frame_test PRIVATE src)
    # For the wlroots and cairo headers only.
    target_compile_definitions(frame_test PRIVATE WLR_USE_UNSTABLE)
    target_link_libraries(frame_test PRIVATE
        wayfaraway_warnings
        PkgConfig::WLROOTS
        PkgConfig::WAYLAND
        PkgConfig::XKB
        PkgConfig::PIXMAN
        PkgConfig::PANGO
    )
    add_test(NAME frame COMMAND frame_test)

    add_executable(icon_grid_test tests/icon_grid_test.cpp)
    target_include_directories(icon_grid_test PRIVATE src)
    target_link_libraries(icon_grid_test PRIVATE wayfaraway_warnings)
    add_test(NAME icon_grid COMMAND icon_grid_test)

    add_executable(placement_test tests/placement_test.cpp)
    target_include_directories(placement_test PRIVATE src)
    # For the wlroots and cairo headers only.
    target_compile_definitions(placement_test PRIVATE WLR_USE_UNSTABLE)
    target_link_libraries(placement_test PRIVATE
        wayfaraway_warnings
        PkgConfig::WLROOTS
        PkgConfig::WAYLAND
        PkgConfig::XKB
        PkgConfig::PIXMAN
        PkgConfig::PANGO
    )
    add_test(NAME placement COMMAND placement_test)

    # Uses wlroots' headless backend, and so has checks at run time only.
    add_executable(cairo_buffer_test tests/cairo_buffer_test.cpp)
    target_include_directories(cairo_buffer_test PRIVATE src)
    target_compile_definitions(cairo_buffer_test PRIVATE WLR_USE_UNSTABLE)
    target_link_libraries(cairo_buffer_test PRIVATE
        wayfaraway_warnings
        PkgConfig::WLROOTS
        PkgConfig::WAYLAND
        PkgConfig::XKB
        PkgConfig::PIXMAN
        PkgConfig::PANGO
    )
    add_test(NAME cairo_buffer COMMAND cairo_buffer_test)

    add_executable(keyboard_test tests/keyboard_test.cpp src/keyboard.cpp)
    target_include_directories(keyboard_test PRIVATE src)
    target_compile_definitions(keyboard_test PRIVATE WLR_USE_UNSTABLE)
    target_link_libraries(keyboard_test PRIVATE
        wayfaraway_warnings
        PkgConfig::WLROOTS
        PkgConfig::WAYLAND
        PkgConfig::XKB
        PkgConfig::PIXMAN
        wayfaraway_freerdp
    )
    add_test(NAME keyboard COMMAND keyboard_test)
endif()

# PAM only reads /etc/pam.d, whatever the install prefix, so this is an
# absolute path rather than one under CMAKE_INSTALL_SYSCONFDIR (which would
# give /usr/etc or /usr/local/etc). DESTDIR is still honoured for packaging.
set(WAYFARAWAY_PAM_DIR "/etc/pam.d" CACHE PATH "Directory to install the PAM service file into")
# The system stack the service file includes for auth and account.
if(CMAKE_SYSTEM_NAME STREQUAL "FreeBSD")
    set(WAYFARAWAY_PAM_INCLUDE_DEFAULT "system")
else()
    set(WAYFARAWAY_PAM_INCLUDE_DEFAULT "system-local-login")
endif()
set(WAYFARAWAY_PAM_INCLUDE "${WAYFARAWAY_PAM_INCLUDE_DEFAULT}"
    CACHE STRING "PAM service that wayfaraway's auth and account stacks include")
configure_file(data/wayfaraway.pam.in ${CMAKE_CURRENT_BINARY_DIR}/wayfaraway.pam @ONLY)

# A systemd user unit, so the desktop can run as a per-user service:
#   systemctl --user enable --now wayfaraway
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(WAYFARAWAY_SYSTEMD_DEFAULT ON)
else()
    set(WAYFARAWAY_SYSTEMD_DEFAULT OFF)
endif()
option(WAYFARAWAY_SYSTEMD "Install a systemd user service" ${WAYFARAWAY_SYSTEMD_DEFAULT})

if(WAYFARAWAY_SYSTEMD)
    # Ask systemd where user units go, relative to our prefix, so a
    # /usr/local install lands in /usr/local/lib/systemd/user.
    set(systemd_user_unit_dir "${CMAKE_INSTALL_PREFIX}/lib/systemd/user")
    pkg_check_modules(SYSTEMD QUIET systemd)
    if(SYSTEMD_FOUND)
        pkg_get_variable(systemd_pc_user_unit_dir systemd systemduserunitdir
            DEFINE_VARIABLES prefix=${CMAKE_INSTALL_PREFIX})
        if(systemd_pc_user_unit_dir)
            set(systemd_user_unit_dir "${systemd_pc_user_unit_dir}")
        endif()
    endif()
    set(WAYFARAWAY_SYSTEMD_USER_UNIT_DIR "${systemd_user_unit_dir}"
        CACHE PATH "Directory to install the systemd user unit into")

    configure_file(data/wayfaraway.service.in ${CMAKE_CURRENT_BINARY_DIR}/wayfaraway.service @ONLY)
endif()

# An rc.d script, so the desktop can run as a service on FreeBSD:
#   sysrc wayfaraway_enable=YES wayfaraway_user=alice
if(CMAKE_SYSTEM_NAME STREQUAL "FreeBSD")
    set(WAYFARAWAY_RC_DEFAULT ON)
else()
    set(WAYFARAWAY_RC_DEFAULT OFF)
endif()
option(WAYFARAWAY_RC "Install a FreeBSD rc.d script" ${WAYFARAWAY_RC_DEFAULT})

if(WAYFARAWAY_RC)
    # Local services live in ${PREFIX}/etc/rc.d, so /usr/local/etc/rc.d.
    set(WAYFARAWAY_RC_DIR "${CMAKE_INSTALL_FULL_SYSCONFDIR}/rc.d"
        CACHE PATH "Directory to install the rc.d script into")
    configure_file(data/wayfaraway.rc.in ${CMAKE_CURRENT_BINARY_DIR}/wayfaraway.rc @ONLY)
endif()

# An OpenRC init script, for Gentoo and other OpenRC systems:
#   ln -s wayfaraway /etc/init.d/wayfaraway.alice
#   rc-update add wayfaraway.alice default
set(WAYFARAWAY_OPENRC_DEFAULT OFF)
foreach(dir /sbin /usr/sbin /usr/bin)
    if(EXISTS ${dir}/openrc-run)
        set(WAYFARAWAY_OPENRC_DEFAULT ON)
    endif()
endforeach()
option(WAYFARAWAY_OPENRC "Install an OpenRC init script" ${WAYFARAWAY_OPENRC_DEFAULT})

if(WAYFARAWAY_OPENRC)
    # Like PAM, OpenRC only looks in /etc, whatever the install prefix.
    set(WAYFARAWAY_OPENRC_INITD_DIR "/etc/init.d" CACHE PATH "Directory to install the OpenRC init script into")
    set(WAYFARAWAY_OPENRC_CONFD_DIR "/etc/conf.d" CACHE PATH "Directory to install the OpenRC service configuration into")
    configure_file(data/wayfaraway.openrc.in ${CMAKE_CURRENT_BINARY_DIR}/wayfaraway.openrc @ONLY)
endif()

# A runit service, for Void Linux:
#   ln -s /etc/sv/wayfaraway /var/service/
set(WAYFARAWAY_RUNIT_DEFAULT OFF)
foreach(dir /sbin /usr/sbin /usr/bin)
    if(EXISTS ${dir}/runsvdir AND IS_DIRECTORY /etc/sv)
        set(WAYFARAWAY_RUNIT_DEFAULT ON)
    endif()
endforeach()
option(WAYFARAWAY_RUNIT "Install a runit service" ${WAYFARAWAY_RUNIT_DEFAULT})

if(WAYFARAWAY_RUNIT)
    set(WAYFARAWAY_RUNIT_DIR "/etc/sv" CACHE PATH "Directory to install the runit service directory into")
    configure_file(data/runit/run.in ${CMAKE_CURRENT_BINARY_DIR}/runit/run @ONLY)
endif()

# s6-rc service definitions, as Artix lays them out:
#   s6-service add default wayfaraway && s6-db-reload
set(WAYFARAWAY_S6_DEFAULT OFF)
foreach(dir /sbin /usr/sbin /usr/bin /bin)
    if(EXISTS ${dir}/s6-rc-compile)
        set(WAYFARAWAY_S6_DEFAULT ON)
    endif()
endforeach()
option(WAYFARAWAY_S6 "Install s6-rc service definitions" ${WAYFARAWAY_S6_DEFAULT})

if(WAYFARAWAY_S6)
    set(WAYFARAWAY_S6_SV_DIR "/etc/s6/sv" CACHE PATH "Directory to install the s6-rc service definitions into")
    set(WAYFARAWAY_S6_CONF_DIR "/etc/s6/config" CACHE PATH "Directory to install the s6 service configuration into")
    configure_file(data/s6/wayfaraway-srv/run.in ${CMAKE_CURRENT_BINARY_DIR}/s6/run @ONLY)
endif()

# dinit service templates, for Chimera Linux, Artix and other dinit systems:
#   dinitctl enable wayfaraway@alice
set(WAYFARAWAY_DINIT_DEFAULT OFF)
foreach(dir /sbin /usr/sbin /usr/bin /bin)
    if(EXISTS ${dir}/dinit)
        set(WAYFARAWAY_DINIT_DEFAULT ON)
    endif()
endforeach()
option(WAYFARAWAY_DINIT "Install dinit service templates" ${WAYFARAWAY_DINIT_DEFAULT})

if(WAYFARAWAY_DINIT)
    set(WAYFARAWAY_DINIT_DIR "/etc/dinit.d" CACHE PATH "Directory to install the dinit services into")
    set(WAYFARAWAY_DINIT_CONF_DIR "/etc/dinit.d/config" CACHE PATH "Directory to install the dinit service configuration into")
    foreach(file wayfaraway@ wayfaraway-setup@ common.sh dinit-setup dinit-run)
        configure_file(data/dinit/${file}.in ${CMAKE_CURRENT_BINARY_DIR}/dinit/${file} @ONLY)
    endforeach()
endif()

# Installs a configuration file only if there is none yet: once installed, it
# is the admin's.
function(wayfaraway_install_config source destination name)
    install(CODE "
        if(NOT EXISTS \"\$ENV{DESTDIR}${destination}/${name}\")
            file(INSTALL \"${source}\" DESTINATION \"${destination}\" RENAME \"${name}\")
        endif()
    ")
endfunction()

install(TARGETS wayfaraway RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
if(WAYFARAWAY_CHKPWD)
    # Installed without the setuid bit: making it setuid root is left to the
    # package (or the admin), see the README.
    install(TARGETS wayfaraway-chkpwd RUNTIME DESTINATION ${CMAKE_INSTALL_LIBEXECDIR})
endif()
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/wayfaraway.pam
    DESTINATION ${WAYFARAWAY_PAM_DIR}
    RENAME wayfaraway)
if(WAYFARAWAY_SYSTEMD)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/wayfaraway.service
        DESTINATION ${WAYFARAWAY_SYSTEMD_USER_UNIT_DIR})
endif()
if(WAYFARAWAY_RC)
    install(PROGRAMS ${CMAKE_CURRENT_BINARY_DIR}/wayfaraway.rc
        DESTINATION ${WAYFARAWAY_RC_DIR}
        RENAME wayfaraway)
endif()
if(WAYFARAWAY_OPENRC)
    install(PROGRAMS ${CMAKE_CURRENT_BINARY_DIR}/wayfaraway.openrc
        DESTINATION ${WAYFARAWAY_OPENRC_INITD_DIR}
        RENAME wayfaraway)
    wayfaraway_install_config(${CMAKE_CURRENT_SOURCE_DIR}/data/wayfaraway.confd
        ${WAYFARAWAY_OPENRC_CONFD_DIR} wayfaraway)
endif()
if(WAYFARAWAY_RUNIT)
    install(PROGRAMS ${CMAKE_CURRENT_BINARY_DIR}/runit/run
        DESTINATION ${WAYFARAWAY_RUNIT_DIR}/wayfaraway)
    install(PROGRAMS data/runit/log/run
        DESTINATION ${WAYFARAWAY_RUNIT_DIR}/wayfaraway/log)
    wayfaraway_install_config(${CMAKE_CURRENT_SOURCE_DIR}/data/runit/conf
        ${WAYFARAWAY_RUNIT_DIR}/wayfaraway conf)
endif()
if(WAYFARAWAY_S6)
    install(FILES data/s6/wayfaraway-srv/type data/s6/wayfaraway-srv/producer-for
        DESTINATION ${WAYFARAWAY_S6_SV_DIR}/wayfaraway-srv)
    install(PROGRAMS ${CMAKE_CURRENT_BINARY_DIR}/s6/run
        DESTINATION ${WAYFARAWAY_S6_SV_DIR}/wayfaraway-srv)
    install(FILES data/s6/wayfaraway-log/type data/s6/wayfaraway-log/consumer-for
        data/s6/wayfaraway-log/pipeline-name
        DESTINATION ${WAYFARAWAY_S6_SV_DIR}/wayfaraway-log)
    install(PROGRAMS data/s6/wayfaraway-log/run
        DESTINATION ${WAYFARAWAY_S6_SV_DIR}/wayfaraway-log)
    wayfaraway_install_config(${CMAKE_CURRENT_SOURCE_DIR}/data/s6/wayfaraway.conf
        ${WAYFARAWAY_S6_CONF_DIR} wayfaraway.conf)
endif()
if(WAYFARAWAY_DINIT)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/dinit/wayfaraway@
        ${CMAKE_CURRENT_BINARY_DIR}/dinit/wayfaraway-setup@
        DESTINATION ${WAYFARAWAY_DINIT_DIR})
    install(PROGRAMS ${CMAKE_CURRENT_BINARY_DIR}/dinit/dinit-setup
        ${CMAKE_CURRENT_BINARY_DIR}/dinit/dinit-run
        DESTINATION ${CMAKE_INSTALL_LIBEXECDIR}/wayfaraway)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/dinit/common.sh
        DESTINATION ${CMAKE_INSTALL_LIBEXECDIR}/wayfaraway
        RENAME dinit-common.sh)
    wayfaraway_install_config(${CMAKE_CURRENT_SOURCE_DIR}/data/dinit/wayfaraway.conf
        ${WAYFARAWAY_DINIT_CONF_DIR} wayfaraway.conf)
endif()
