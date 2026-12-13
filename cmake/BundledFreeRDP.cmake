# Builds FreeRDP 3 from a source tree as static libraries holding only what
# wayfaraway uses: the core library, the server library and the server
# channels. This is for systems whose FreeRDP package leaves the server
# library out, such as FreeBSD's.
#
# It is built while configuring, so its CMake package files exist by the
# time find_package() looks for them. It is only rebuilt when the source tree
# or the options below change. Nothing is downloaded: a FreeBSD port, for
# one, fetches the FreeRDP release alongside wayfaraway and points
# WAYFARAWAY_FREERDP_SOURCE_DIR at it.
#
# Defines the interface target wayfaraway_freerdp.

set(WAYFARAWAY_FREERDP_SOURCE_DIR "" CACHE PATH "FreeRDP 3 source tree to build when WAYFARAWAY_BUNDLED_FREERDP is on")
if(NOT EXISTS "${WAYFARAWAY_FREERDP_SOURCE_DIR}/CMakeLists.txt")
    message(FATAL_ERROR "WAYFARAWAY_BUNDLED_FREERDP needs WAYFARAWAY_FREERDP_SOURCE_DIR set to a FreeRDP 3 source tree")
endif()

set(freerdp_build_dir ${CMAKE_BINARY_DIR}/freerdp-build)
set(freerdp_prefix ${CMAKE_BINARY_DIR}/freerdp)

set(freerdp_args
    -DCMAKE_BUILD_TYPE=Release
    -DCMAKE_INSTALL_PREFIX=${freerdp_prefix}
    -DCMAKE_INSTALL_LIBDIR=lib
    -DBUILD_SHARED_LIBS=OFF
    -DCMAKE_POSITION_INDEPENDENT_CODE=ON
    -DBUILD_TESTING=OFF
    # The server side only.
    -DWITH_CLIENT_COMMON=OFF -DWITH_CLIENT=OFF -DWITH_CLIENT_CHANNELS=OFF
    -DWITH_SERVER=ON -DWITH_SERVER_INTERFACE=ON
    -DWITH_CHANNELS=ON -DWITH_SERVER_CHANNELS=ON
    -DWITH_SHADOW=OFF -DWITH_PROXY=OFF -DWITH_PLATFORM_SERVER=OFF -DWITH_SAMPLE=OFF
    -DWITH_MANPAGES=OFF -DWITH_WINPR_TOOLS=OFF
    # No optional libraries beyond OpenSSL: whatever FreeRDP finds here ends
    # up linked into wayfaraway.
    -DWITH_FFMPEG=OFF -DWITH_DSP_FFMPEG=OFF -DWITH_SWSCALE=OFF -DWITH_CAIRO=OFF
    -DWITH_OPENH264=OFF -DWITH_FAAC=OFF -DWITH_FAAD2=OFF -DWITH_LAME=OFF
    -DWITH_GSM=OFF -DWITH_SOXR=OFF -DWITH_OPUS=OFF
    -DWITH_ALSA=OFF -DWITH_PULSE=OFF -DWITH_OSS=OFF -DWITH_SNDIO=OFF
    -DWITH_X11=OFF -DWITH_WAYLAND=OFF -DWITH_CUPS=OFF -DWITH_FUSE=OFF
    -DWITH_PCSC=OFF -DWITH_SMARTCARD_PCSC=OFF -DWITH_PKCS11=OFF
    -DWITH_KRB5=OFF -DWITH_JSON_DISABLED=ON -DWITH_AAD=OFF -DWITH_URIPARSER=OFF
    -DWITH_SYSTEMD=OFF -DWITH_UNICODE_BUILTIN=ON
    -DWINPR_UTILS_IMAGE_PNG=OFF -DWINPR_UTILS_IMAGE_JPEG=OFF -DWINPR_UTILS_IMAGE_WEBP=OFF
    -DCHANNEL_URBDRC=OFF
)
# The same OpenSSL as wayfaraway itself.
if(OPENSSL_ROOT_DIR)
    list(APPEND freerdp_args -DOPENSSL_ROOT_DIR=${OPENSSL_ROOT_DIR})
endif()

string(SHA256 freerdp_stamp "${WAYFARAWAY_FREERDP_SOURCE_DIR};${CMAKE_GENERATOR};${freerdp_args}")
set(freerdp_stamp_file ${freerdp_prefix}/wayfaraway-stamp)
set(freerdp_built_stamp "")
if(EXISTS ${freerdp_stamp_file})
    file(READ ${freerdp_stamp_file} freerdp_built_stamp)
endif()

if(NOT freerdp_built_stamp STREQUAL freerdp_stamp)
    message(STATUS "Building bundled FreeRDP from ${WAYFARAWAY_FREERDP_SOURCE_DIR}")
    file(REMOVE_RECURSE ${freerdp_build_dir} ${freerdp_prefix})
    set(generator_args -G ${CMAKE_GENERATOR})
    if(CMAKE_MAKE_PROGRAM)
        list(APPEND generator_args -DCMAKE_MAKE_PROGRAM=${CMAKE_MAKE_PROGRAM})
    endif()
    cmake_host_system_information(RESULT jobs QUERY NUMBER_OF_LOGICAL_CORES)
    execute_process(
        COMMAND ${CMAKE_COMMAND} -S ${WAYFARAWAY_FREERDP_SOURCE_DIR} -B ${freerdp_build_dir}
            ${generator_args} ${freerdp_args}
        COMMAND_ERROR_IS_FATAL ANY)
    execute_process(
        COMMAND ${CMAKE_COMMAND} --build ${freerdp_build_dir} --parallel ${jobs}
        COMMAND_ERROR_IS_FATAL ANY)
    execute_process(
        COMMAND ${CMAKE_COMMAND} --install ${freerdp_build_dir}
        COMMAND_ERROR_IS_FATAL ANY)
    file(WRITE ${freerdp_stamp_file} "${freerdp_stamp}")
endif()

# Point each package at the bundled copy, so a system FreeRDP is never
# picked up in its place, not even as a dependency.
set(WinPR_DIR ${freerdp_prefix}/lib/cmake/WinPR3)
set(FreeRDP_DIR ${freerdp_prefix}/lib/cmake/FreeRDP3)
set(FreeRDP-Server_DIR ${freerdp_prefix}/lib/cmake/FreeRDP-Server3)
find_package(FreeRDP-Server 3 REQUIRED CONFIG NO_DEFAULT_PATH)

add_library(wayfaraway_freerdp INTERFACE)
target_link_libraries(wayfaraway_freerdp INTERFACE freerdp-server freerdp winpr)
