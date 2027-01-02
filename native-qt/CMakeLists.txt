cmake_minimum_required(VERSION 3.24)

# Set Apple defaults before compiler detection, without changing cross builds
# that explicitly target another system from a Mac host.
if(CMAKE_HOST_APPLE AND (NOT DEFINED CMAKE_SYSTEM_NAME OR CMAKE_SYSTEM_NAME STREQUAL "Darwin"))
    set(CMAKE_OSX_ARCHITECTURES "arm64" CACHE STRING "macOS target architecture")
    set(CMAKE_OSX_DEPLOYMENT_TARGET "14.2" CACHE STRING "Minimum supported macOS version")
endif()
project(game-capture-native-qt VERSION 0.2.72 LANGUAGES CXX)

if(APPLE)
    if(NOT CMAKE_OSX_ARCHITECTURES STREQUAL "arm64")
        message(FATAL_ERROR "The macOS port supports arm64 only. Configure with -DCMAKE_OSX_ARCHITECTURES=arm64.")
    endif()
    if(CMAKE_OSX_DEPLOYMENT_TARGET VERSION_LESS "14.2")
        message(FATAL_ERROR "The macOS port requires CMAKE_OSX_DEPLOYMENT_TARGET >= 14.2.")
    endif()
    enable_language(OBJCXX)
endif()
# CMake 4 removed compatibility modes older than 3.5. Opus 1.4 still
# declares a 3.1 minimum, so give bundled dependencies the modern floor
# without requiring developers to pass an extra configure flag.
if(CMAKE_VERSION VERSION_GREATER_EQUAL "4.0")
    set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(APPLE)
    set(CMAKE_OBJCXX_STANDARD 20)
    set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)
endif()
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

if(WIN32)
    add_definitions(-DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -DNOMINMAX -D_COROUTINE_ABI=1)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)

option(VERSUS_USE_NVENC "Enable NVIDIA NVENC hardware encoding" ${WIN32})
option(VERSUS_USE_GRAPHICS_CAPTURE "Enable Windows Graphics Capture API (requires WinRT)" ${WIN32})
option(VERSUS_USE_SPOUT "Enable Spout2 source support on Windows" ${WIN32})
option(VERSUS_LINUX_PORTABLE "Select portable Linux archives instead of DEB updates" OFF)
if(VERSUS_LINUX_PORTABLE)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
        message(FATAL_ERROR "VERSUS_LINUX_PORTABLE is only supported on Linux")
    endif()
    add_compile_definitions(VERSUS_LINUX_PORTABLE)
endif()

find_package(Threads REQUIRED)
find_package(Qt6 REQUIRED COMPONENTS Widgets Network Concurrent)
if(APPLE AND Qt6_VERSION VERSION_LESS "6.9.3")
    message(FATAL_ERROR "The Mac port requires Qt >= 6.9.3 for Cocoa accessibility ownership fixes. See cmake/build-qt-macos.cmake for the pinned dependency build.")
endif()

include(FetchContent)

FetchContent_Declare(
    mbedtls
    GIT_REPOSITORY https://github.com/Mbed-TLS/mbedtls.git
    GIT_TAG v3.6.7
)
set(ENABLE_TESTING OFF CACHE BOOL "" FORCE)
set(ENABLE_PROGRAMS OFF CACHE BOOL "" FORCE)
set(MBEDTLS_FATAL_WARNINGS OFF CACHE BOOL "" FORCE)
set(CMAKE_POSITION_INDEPENDENT_CODE ON CACHE BOOL "" FORCE)
add_compile_definitions(MBEDTLS_SSL_DTLS_SRTP)
FetchContent_MakeAvailable(mbedtls)

set(MbedTLS_INCLUDE_DIR "${mbedtls_SOURCE_DIR}/include" CACHE PATH "" FORCE)
set(MbedTLS_LIBRARY mbedtls CACHE STRING "" FORCE)
set(MbedX509_LIBRARY mbedx509 CACHE STRING "" FORCE)
set(MbedCrypto_LIBRARY mbedcrypto CACHE STRING "" FORCE)
set(MBEDTLS_INCLUDE_DIRS "${mbedtls_SOURCE_DIR}/include" CACHE PATH "" FORCE)
set(MBEDTLS_LIBRARIES mbedtls mbedx509 mbedcrypto CACHE STRING "" FORCE)
set(MbedTLS_FOUND TRUE CACHE BOOL "" FORCE)
set(MBEDTLS_FOUND TRUE CACHE BOOL "" FORCE)
if(NOT TARGET MbedTLS::mbedtls)
    add_library(MbedTLS::mbedtls ALIAS mbedtls)
endif()
if(NOT TARGET MbedTLS::mbedx509)
    add_library(MbedTLS::mbedx509 ALIAS mbedx509)
endif()
if(NOT TARGET MbedTLS::mbedcrypto)
    add_library(MbedTLS::mbedcrypto ALIAS mbedcrypto)
endif()
if(APPLE)
    # libdatachannel's finder also uses these names and appends properties to
    # them. Forward to the actual bundled targets without probing not-yet-built
    # libraries with otool (ALIAS targets cannot accept the finder's properties).
    foreach(component TLS X509 Crypto)
        string(TOLOWER "mbed${component}" bundled_target)
        add_library(MbedTLS::Mbed${component} INTERFACE IMPORTED GLOBAL)
        target_link_libraries(MbedTLS::Mbed${component} INTERFACE ${bundled_target})
    endforeach()
endif()

FetchContent_Declare(
    libdatachannel
    GIT_REPOSITORY https://github.com/paullouisageneau/libdatachannel.git
    # v0.24.3 plus the upstream Mbed TLS fragmented-ClientHello datagram-length fix.
    GIT_TAG 8a495c3523c4ecd52cd4ae4796ab9718b83bb0cb
)
set(NO_MEDIA OFF CACHE BOOL "" FORCE)
set(USE_MBEDTLS ON CACHE BOOL "" FORCE)
set(NO_WEBSOCKET OFF CACHE BOOL "" FORCE)
set(PREFER_SYSTEM_LIB OFF CACHE BOOL "" FORCE)
set(USE_SYSTEM_SRTP OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(BUILD_INSTALL OFF CACHE BOOL "" FORCE)
set(LIBSRTP_INSTALL_CMAKE OFF CACHE BOOL "" FORCE)
set(CMAKE_SKIP_INSTALL_RULES ON CACHE BOOL "" FORCE)
set(NO_EXAMPLES ON CACHE BOOL "" FORCE)
set(NO_TESTS ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(libdatachannel)
include(cmake/patch-libjuice.cmake)
game_capture_patch_libjuice("${libdatachannel_SOURCE_DIR}")
include(cmake/patch-relay-policy.cmake)
game_capture_patch_relay_policy("${libdatachannel_SOURCE_DIR}")
if(WIN32)
    # libdatachannel disables Windows WSS verification even when the caller
    # supplies a CA bundle. Opt into its verified transport only for requests
    # with explicit roots (Chunkcast). Leave other connections unchanged.
    game_capture_patch_relay_source("${libdatachannel_SOURCE_DIR}/src/impl/websocket.cpp"
        "ab7332168c7e74bfe5c1c36627a833f82cbf29dd5d8d9c7a2565fcd64b51d776"
        "e3c7902105995555cbf56d5cc69baa4db8d1db1f3e7f9bc62f89b6fd9239a5f9"
        "if (std::exchange(verify, false))"
        "if (!config.caCertificatePemFile && std::exchange(verify, false))" "" "")
endif()

# Exclude shared library target from default build
if(TARGET datachannel)
    set_target_properties(datachannel PROPERTIES EXCLUDE_FROM_ALL TRUE)
endif()

# Fix mbedtls library search path for datachannel-static
if(TARGET datachannel-static)
    target_link_directories(datachannel-static PUBLIC ${CMAKE_BINARY_DIR}/lib)
endif()
if(TARGET juice-static)
    target_link_directories(juice-static PUBLIC ${CMAKE_BINARY_DIR}/lib)
endif()

FetchContent_Declare(
    spdlog
    GIT_REPOSITORY https://github.com/gabime/spdlog.git
    GIT_TAG v1.13.0
)
if(APPLE)
    # The pinned bundled fmt rejects valid format strings with AppleClang 21.
    # Use spdlog's supported C++20 formatter on macOS, retaining compile-time
    # format checking and the existing Windows dependency/configuration.
    set(SPDLOG_USE_STD_FORMAT ON CACHE BOOL "Use std::format on macOS" FORCE)
endif()
FetchContent_MakeAvailable(spdlog)

FetchContent_Declare(
    cxxopts
    GIT_REPOSITORY https://github.com/jarro2783/cxxopts.git
    GIT_TAG v3.1.1
)
FetchContent_MakeAvailable(cxxopts)

FetchContent_Declare(
    opus
    GIT_REPOSITORY https://github.com/xiph/opus.git
    GIT_TAG v1.4
)
set(OPUS_BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(OPUS_BUILD_TESTING OFF CACHE BOOL "" FORCE)
if(APPLE)
    # arm64 Apple CPUs have NEON; Opus 1.4 only recognizes the aarch64 spelling
    # for this default and has no macOS runtime CPU detection implementation.
    set(OPUS_MAY_HAVE_NEON OFF CACHE BOOL "No runtime NEON probing on Apple Silicon" FORCE)
    set(OPUS_PRESUME_NEON ON CACHE BOOL "Apple Silicon has NEON" FORCE)
endif()
FetchContent_MakeAvailable(opus)
if(APPLE AND NOT OPUS_DISABLE_INTRINSICS)
    # Opus 1.4 gates NEON declarations on MAY_HAVE even for a PRESUME_NEON
    # build. Supply the declarations without enabling its Linux-only ARM probe.
    target_compile_definitions(opus PRIVATE OPUS_ARM_MAY_HAVE_NEON OPUS_ARM_MAY_HAVE_NEON_INTR)
endif()

if(WIN32 AND VERSUS_USE_SPOUT)
    set(SPOUT_BUILD_LIBRARY ON CACHE BOOL "" FORCE)
    set(SPOUT_BUILD_SPOUTDX ON CACHE BOOL "" FORCE)
    set(SPOUT_BUILD_CMT OFF CACHE BOOL "" FORCE)
    set(SPOUT_NO_GLOBAL_WARNING ON CACHE BOOL "" FORCE)
    set(SKIP_INSTALL_ALL ON CACHE BOOL "" FORCE)
    FetchContent_Declare(
        spout2
        GIT_REPOSITORY https://github.com/leadedge/Spout2.git
        GIT_TAG 2.007.017
    )
    FetchContent_MakeAvailable(spout2)
    if(MSVC)
        foreach(SPOUT_TARGET Spout_static SpoutLibrary_static Spout SpoutLibrary
                SpoutDX_static SpoutDX SpoutDX9_static SpoutDX9 SpoutDX12_static SpoutDX12)
            if(TARGET ${SPOUT_TARGET})
                target_compile_options(${SPOUT_TARGET} PRIVATE /UWIN32_LEAN_AND_MEAN)
            endif()
        endforeach()
    endif()
    foreach(SPOUT_TARGET Spout SpoutLibrary SpoutDX SpoutDX9_static SpoutDX9 SpoutDX12_static SpoutDX12)
        if(TARGET ${SPOUT_TARGET})
            set_target_properties(${SPOUT_TARGET} PROPERTIES EXCLUDE_FROM_ALL TRUE)
        endif()
    endforeach()
endif()

# These files retain their Windows implementations and non-Windows stubs until
# each Mac backend is introduced. Select replacements here, once, so the app
# and versus-lib always compile the same platform implementations.
set(VERSUS_PLATFORM_SOURCES
    src/platform/capabilities.cpp
    src/video/camera_capture.cpp
    src/video/spout_capture.cpp
    src/video/window_capture.cpp
    src/video/video_encoder.cpp
    src/audio/window_audio_capture_core.cpp
)
if(WIN32)
    # Only the two C ABI headers are used. Do not build the driver examples.
    FetchContent_Declare(cwasio
        URL https://codeload.github.com/s13n/cwASIO/zip/a7f1080f3b38df6cd750ffc042f883a24d17ad5d
        URL_HASH SHA256=c74794376bd6c8a385b37a15c19e3bf4cf85a5045257adb1538ac3f2885c6373
        SOURCE_SUBDIR headers-only)
    FetchContent_MakeAvailable(cwasio)
    set_source_files_properties(src/audio/asio_input.cpp PROPERTIES INCLUDE_DIRECTORIES "${cwasio_SOURCE_DIR}/src")
    list(APPEND VERSUS_PLATFORM_SOURCES src/audio/asio_input.cpp src/output/chunkcast.cpp src/output/chunkcast_wire.cpp)
endif()
if(APPLE)
    include(cmake/x264-macos.cmake)
    include(cmake/syphon-macos.cmake)
    list(REMOVE_ITEM VERSUS_PLATFORM_SOURCES src/video/window_capture.cpp src/video/camera_capture.cpp src/audio/window_audio_capture_core.cpp)
    list(APPEND VERSUS_PLATFORM_SOURCES src/platform/macos/media_activity.mm src/platform/macos/syphon_capture.mm src/platform/macos/app_paths.cpp src/platform/macos/window_capture.mm
        src/platform/macos/source_list.cpp include/versus/platform/macos_source_list.h
        src/platform/macos/audio_choices.cpp include/versus/platform/macos_audio_choices.h
        src/platform/macos/video_encoder.cpp src/platform/posix/ffmpeg_encoder.cpp src/platform/macos/ffmpeg.cpp src/platform/posix/ffmpeg.cpp src/platform/macos/system_resources.cpp src/platform/macos/network.mm src/platform/macos/audio_capture.mm src/platform/macos/audio_input.mm src/platform/macos/camera_capture.mm src/platform/macos/output_profiles.mm)
    set_source_files_properties(src/platform/macos/media_activity.mm src/platform/macos/syphon_capture.mm src/platform/macos/window_capture.mm src/platform/macos/network.mm src/platform/macos/audio_capture.mm src/platform/macos/audio_input.mm src/platform/macos/camera_capture.mm src/platform/macos/output_profiles.mm
        PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    set(VERSUS_PLATFORM_LIBRARIES "-framework ScreenCaptureKit" "-framework CoreMedia"
        "-framework CoreVideo" "-framework CoreGraphics" "-framework Foundation"
        "-framework VideoToolbox" "-framework CoreAudio" "-framework AVFoundation" "-framework Security" "-framework LocalAuthentication" versus-x264 versus-syphon)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    include(cmake/platform-linux.cmake)
endif()

set(VERSUS_COMMON_SOURCES
    src/video/window_capture_common.cpp
    src/app/alpha_frame_pairer.cpp
    src/app/peer_operation_executor.cpp
    src/app/versus_app.cpp
    src/app/dual_stream_policy.cpp
    src/control/local_control_server.cpp
    src/diagnostics/crash_reporter.cpp
    src/ui/main_window.cpp
    src/ui/main_window_control.cpp
    src/ui/update_checker.cpp
    src/ui/window_list_widget.cpp
    src/ui/stats_panel.cpp
    src/signaling/vdo_signaling.cpp
    src/webrtc/webrtc_client.cpp
    src/output/output_config.cpp
    src/output/output_session.cpp
    src/webrtc/ice_config.cpp
    src/audio/audio_format_converter.cpp
    src/audio/opus_encoder.cpp
    ${VERSUS_PLATFORM_SOURCES}
)

set(VERSUS_HEADERS
    include/versus/app/alpha_frame_pairer.h
    include/versus/app/peer_operation_executor.h
    include/versus/app/keyframe_request_policy.h
    include/versus/app/versus_app.h
    include/versus/app/dual_stream_policy.h
    include/versus/control/local_control_server.h
    include/versus/diagnostics/crash_reporter.h
    include/versus/ui/main_window.h
    include/versus/ui/update_checker.h
    include/versus/ui/window_list_widget.h
    include/versus/ui/stats_panel.h
    include/versus/signaling/vdo_signaling.h
    include/versus/webrtc/webrtc_client.h
    include/versus/output/output_session.h
    include/versus/webrtc/ice_config.h
    include/versus/video/aspect_fit.h
    include/versus/video/camera_capture.h
    include/versus/video/spout_capture.h
    include/versus/video/window_capture.h
    include/versus/video/video_encoder.h
    include/versus/audio/audio_format_converter.h
    include/versus/audio/opus_encoder.h
    include/versus/audio/window_audio_capture_core.h
)

# Qt resource files
qt6_add_resources(VERSUS_RESOURCES resources/resources.qrc)

# Windows resource file for application icon
if(WIN32)
    set(APP_ICON_RC ${CMAKE_CURRENT_SOURCE_DIR}/resources/app.rc)
endif()

add_executable(game-capture WIN32 src/main.cpp ${VERSUS_COMMON_SOURCES} ${VERSUS_HEADERS} ${VERSUS_RESOURCES} ${APP_ICON_RC})
if(WIN32)
    qt_add_resources(game-capture cwasio_notice PREFIX "/licenses/cwASIO"
        BASE "${cwasio_SOURCE_DIR}" FILES "${cwasio_SOURCE_DIR}/LICENSE")
endif()

set_target_properties(game-capture PROPERTIES AUTOMOC ON)

target_compile_definitions(game-capture PRIVATE
    APP_VERSION="${PROJECT_VERSION}"
)

target_include_directories(game-capture PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(game-capture PRIVATE
    ${VERSUS_PLATFORM_LIBRARIES}
    Threads::Threads
    Qt6::Widgets
    Qt6::Network
    Qt6::Concurrent
    spdlog::spdlog
    cxxopts::cxxopts
    datachannel-static
    mbedtls
    mbedx509
    mbedcrypto
    opus
)

target_include_directories(game-capture PRIVATE
    ${opus_SOURCE_DIR}/include
    ${libdatachannel_SOURCE_DIR}/deps/json/include
)

if(WIN32 AND VERSUS_USE_SPOUT AND TARGET SpoutDX_static AND TARGET SpoutLibrary_static)
    target_link_libraries(game-capture PRIVATE SpoutDX_static SpoutLibrary_static)
    target_include_directories(game-capture PRIVATE
        ${spout2_SOURCE_DIR}/SPOUTSDK/SpoutDirectX/SpoutDX
        ${spout2_SOURCE_DIR}/SPOUTSDK/SpoutLibrary)
    target_compile_definitions(game-capture PRIVATE VERSUS_USE_SPOUT)
endif()

if(WIN32)
    target_link_libraries(game-capture PRIVATE
        ole32
        crypt32
        oleaut32
        uuid
        user32
        gdi32
        shlwapi
        winmm
        dwmapi
        d3d11
        dxgi
        dbghelp
        winhttp
        runtimeobject
        mf
        mfplat
        strmiids
        mfreadwrite
        mfuuid
    )

    set(VERSUS_FFMPEG_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/ffmpeg-win64" CACHE PATH "Optional staged FFmpeg bundle root; expected to contain bin/ffmpeg.exe")
    set(VERSUS_BUNDLE_FFMPEG "" CACHE FILEPATH "Legacy optional ffmpeg.exe override copied to ffmpeg/bin/ffmpeg.exe")
    if(EXISTS "${VERSUS_FFMPEG_ROOT}/bin/ffmpeg.exe")
        message(STATUS "Staging FFmpeg bundle from ${VERSUS_FFMPEG_ROOT}")
        add_custom_command(TARGET game-capture POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E rm -rf "$<TARGET_FILE_DIR:game-capture>/ffmpeg"
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${VERSUS_FFMPEG_ROOT}"
                "$<TARGET_FILE_DIR:game-capture>/ffmpeg")
    elseif(VERSUS_BUNDLE_FFMPEG AND EXISTS "${VERSUS_BUNDLE_FFMPEG}")
        message(STATUS "Staging legacy ffmpeg.exe from ${VERSUS_BUNDLE_FFMPEG}")
        add_custom_command(TARGET game-capture POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:game-capture>/ffmpeg/bin"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${VERSUS_BUNDLE_FFMPEG}"
                "$<TARGET_FILE_DIR:game-capture>/ffmpeg/bin/ffmpeg.exe")
    else()
        message(STATUS "FFmpeg bundle not staged; release packaging will fail unless native-qt/tools/fetch-ffmpeg-lgpl.ps1 is run or missing FFmpeg is explicitly allowed")
    endif()
endif()

if(WIN32 AND VERSUS_USE_NVENC)
    target_compile_definitions(game-capture PRIVATE VERSUS_USE_NVENC)
endif()

if(WIN32 AND VERSUS_USE_GRAPHICS_CAPTURE)
    target_compile_definitions(game-capture PRIVATE VERSUS_USE_GRAPHICS_CAPTURE)
endif()

if(APPLE)
    include(cmake/platform-macos.cmake)
endif()

# WebSocket test executable
add_executable(test-websocket src/test_websocket.cpp)
target_link_libraries(test-websocket PRIVATE
    Threads::Threads
    datachannel-static
    mbedtls
    mbedx509
    mbedcrypto
)
if(WIN32)
    target_link_libraries(test-websocket PRIVATE ws2_32 bcrypt)
endif()

# Stream test executable (minimal WebRTC signaling test)
add_executable(test-stream src/test_stream.cpp)
target_link_libraries(test-stream PRIVATE
    Threads::Threads
    datachannel-static
    mbedtls
    mbedx509
    mbedcrypto
)
target_include_directories(test-stream PRIVATE
    ${libdatachannel_SOURCE_DIR}/deps/json/include
)
if(WIN32)
    target_link_libraries(test-stream PRIVATE ws2_32 bcrypt)
endif()

# Testing
option(VERSUS_BUILD_TESTS "Build tests" OFF)

if(VERSUS_BUILD_TESTS)
    enable_testing()
    find_package(Qt6 REQUIRED COMPONENTS Test Network)

    # Ensure Qt runtime DLLs and platform plugins are found when running tests via ctest.
    set(QT_PLUGIN_PATH_FOR_TESTS "")
    set(QT_RUNTIME_PATH_FOR_TESTS "")
    foreach(QT6_ROOT_CANDIDATE "${Qt6_DIR}/../.." "${Qt6_DIR}/../../..")
        get_filename_component(QT6_PACKAGE_ROOT "${QT6_ROOT_CANDIDATE}" ABSOLUTE)
        if(EXISTS "${QT6_PACKAGE_ROOT}/Qt6/plugins")
            set(QT_PLUGIN_PATH_FOR_TESTS "${QT6_PACKAGE_ROOT}/Qt6/plugins")
            if(EXISTS "${QT6_PACKAGE_ROOT}/bin")
                set(QT_RUNTIME_PATH_FOR_TESTS "${QT6_PACKAGE_ROOT}/bin")
            endif()
            break()
        endif()
        if(EXISTS "${QT6_PACKAGE_ROOT}/plugins")
            set(QT_PLUGIN_PATH_FOR_TESTS "${QT6_PACKAGE_ROOT}/plugins")
            if(EXISTS "${QT6_PACKAGE_ROOT}/bin")
                set(QT_RUNTIME_PATH_FOR_TESTS "${QT6_PACKAGE_ROOT}/bin")
            endif()
            break()
        endif()
    endforeach()
    if(QT_PLUGIN_PATH_FOR_TESTS STREQUAL "")
        set(QT_PLUGIN_PATH_FOR_TESTS "${Qt6_DIR}")
    endif()
    set(VERSUS_QT_TEST_ENVIRONMENT
        "QT_PLUGIN_PATH=${QT_PLUGIN_PATH_FOR_TESTS}"
        "QT_QPA_PLATFORM=offscreen")
    function(versus_set_qt_test_environment TEST_NAME)
        set_tests_properties(${TEST_NAME} PROPERTIES
            ENVIRONMENT "${VERSUS_QT_TEST_ENVIRONMENT}")
        if(NOT QT_RUNTIME_PATH_FOR_TESTS STREQUAL "")
            set_tests_properties(${TEST_NAME} PROPERTIES
                ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${QT_RUNTIME_PATH_FOR_TESTS}")
        endif()
    endfunction()

    # Library target for testable code (without main.cpp)
    add_library(versus-lib STATIC ${VERSUS_COMMON_SOURCES} ${VERSUS_HEADERS} ${VERSUS_RESOURCES})
    set_target_properties(versus-lib PROPERTIES AUTOMOC ON)
    target_compile_definitions(versus-lib PUBLIC
        APP_VERSION="${PROJECT_VERSION}"
    )
    target_include_directories(versus-lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_link_libraries(versus-lib PUBLIC
        ${VERSUS_PLATFORM_LIBRARIES}
        Threads::Threads
        Qt6::Widgets
        Qt6::Network
        Qt6::Concurrent
        spdlog::spdlog
        datachannel-static
        mbedtls
        mbedx509
        mbedcrypto
        opus
    )
    target_include_directories(versus-lib PUBLIC
        ${opus_SOURCE_DIR}/include
        ${libdatachannel_SOURCE_DIR}/deps/json/include
    )
    if(WIN32 AND VERSUS_USE_SPOUT AND TARGET SpoutDX_static AND TARGET SpoutLibrary_static)
        target_link_libraries(versus-lib PUBLIC SpoutDX_static SpoutLibrary_static)
        target_include_directories(versus-lib PUBLIC
            ${spout2_SOURCE_DIR}/SPOUTSDK/SpoutDirectX/SpoutDX
            ${spout2_SOURCE_DIR}/SPOUTSDK/SpoutLibrary)
        target_compile_definitions(versus-lib PUBLIC VERSUS_USE_SPOUT)
    endif()
    if(WIN32)
        target_link_libraries(versus-lib PUBLIC
            ole32 crypt32 oleaut32 uuid user32 gdi32 shlwapi winmm dwmapi d3d11 dxgi winhttp
            dbghelp runtimeobject mf mfplat mfreadwrite mfuuid strmiids
        )
    endif()
    if(WIN32 AND VERSUS_USE_NVENC)
        target_compile_definitions(versus-lib PUBLIC VERSUS_USE_NVENC)
    endif()
    if(WIN32 AND VERSUS_USE_GRAPHICS_CAPTURE)
        target_compile_definitions(versus-lib PUBLIC VERSUS_USE_GRAPHICS_CAPTURE)
    endif()

    add_executable(test_platform_capabilities tests/test_platform_capabilities.cpp)
    set_target_properties(test_platform_capabilities PROPERTIES AUTOMOC ON)
    target_link_libraries(test_platform_capabilities PRIVATE versus-lib Qt6::Test)
    add_test(NAME PlatformCapabilitiesGate COMMAND test_platform_capabilities)
    versus_set_qt_test_environment(PlatformCapabilitiesGate)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        # Reuse the existing POSIX probe contract gate on Linux as well.
        add_executable(test_posix_ffmpeg tests/test_macos_ffmpeg.cpp)
        set_target_properties(test_posix_ffmpeg PROPERTIES AUTOMOC ON)
        target_link_libraries(test_posix_ffmpeg PRIVATE versus-lib Qt6::Test)
        add_test(NAME PosixFfmpegGate COMMAND test_posix_ffmpeg)
    endif()
    if(APPLE)
        # Native texture-transfer gate and owned sender fixture.
        add_executable(macos_syphon_fixture e2e/macos-syphon-fixture.mm)
        set_target_properties(macos_syphon_fixture PROPERTIES OUTPUT_NAME "macos-syphon-fixture")
        set_source_files_properties(e2e/macos-syphon-fixture.mm src/platform/macos/syphon_capture.mm
            PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
        target_link_libraries(macos_syphon_fixture PRIVATE versus-syphon "-framework AppKit")
        add_executable(test_macos_syphon tests/test_macos_syphon.cpp src/platform/macos/syphon_capture.mm
            src/video/window_capture_common.cpp)
        set_target_properties(test_macos_syphon PROPERTIES AUTOMOC ON)
        target_include_directories(test_macos_syphon PRIVATE include)
        target_link_libraries(test_macos_syphon PRIVATE versus-syphon Qt6::Gui Qt6::Test "-framework Foundation")
        add_dependencies(test_macos_syphon macos_syphon_fixture)
        add_test(NAME MacSyphonGate COMMAND test_macos_syphon)
        set_tests_properties(MacSyphonGate PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=cocoa" TIMEOUT 120)
        # ScreenCaptureKit requires an initialized WindowServer connection;
        # offscreen Qt intentionally does not establish one.
        set_tests_properties(PlatformCapabilitiesGate PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=cocoa")
        add_executable(test_macos_i420 tests/test_macos_i420.cpp)
        target_include_directories(test_macos_i420 PRIVATE include)
        add_test(NAME MacI420ArithmeticGate COMMAND test_macos_i420)

        add_executable(test_macos_fitted_rows tests/test_macos_fitted_rows.cpp)
        target_include_directories(test_macos_fitted_rows PRIVATE include)
        target_link_libraries(test_macos_fitted_rows PRIVATE Qt6::Gui)
        add_test(NAME MacFittedRowsGate COMMAND test_macos_fitted_rows)

        add_executable(test_macos_encoder tests/test_macos_encoder.cpp)
        set_target_properties(test_macos_encoder PROPERTIES AUTOMOC ON)
        target_link_libraries(test_macos_encoder PRIVATE versus-lib Qt6::Test)
        add_test(NAME MacEncoderGate COMMAND test_macos_encoder)
        versus_set_qt_test_environment(MacEncoderGate)
        if(EXISTS "${VERSUS_MAC_FFMPEG_ROOT}/bin/ffmpeg")
            set_property(TEST MacEncoderGate APPEND PROPERTY ENVIRONMENT
                "VERSUS_GATE_FFMPEG=${VERSUS_MAC_FFMPEG_ROOT}/bin/ffmpeg")
        endif()
        add_executable(macos_audio_tone e2e/macos-audio-tone.mm)
        set_target_properties(macos_audio_tone PROPERTIES OUTPUT_NAME "macos-audio-tone")
        add_executable(macos_audio_input_fixture e2e/macos-audio-input-fixture.mm)
        set_target_properties(macos_audio_input_fixture PROPERTIES OUTPUT_NAME "macos-audio-input-fixture")
        set_source_files_properties(e2e/macos-audio-input-fixture.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
        target_link_libraries(macos_audio_input_fixture PRIVATE "-framework Foundation" "-framework CoreAudio")
        set_source_files_properties(e2e/macos-audio-tone.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
        target_link_libraries(macos_audio_tone PRIVATE "-framework Foundation" "-framework AVFoundation" "-framework CoreAudio" "-framework AudioUnit")
        add_executable(macos_ui_control e2e/macos-ui-control.mm)
        set_target_properties(macos_ui_control PROPERTIES OUTPUT_NAME "macos-ui-control")
        set_source_files_properties(e2e/macos-ui-control.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
        target_link_libraries(macos_ui_control PRIVATE "-framework Foundation" "-framework AppKit" "-framework ApplicationServices")
        add_executable(macos_camera_fixture e2e/macos-camera-fixture.mm)
        add_executable(macos_alpha_fixture e2e/macos-alpha-fixture.mm)
        set_target_properties(macos_alpha_fixture PROPERTIES OUTPUT_NAME "macos-alpha-fixture")
        set_source_files_properties(e2e/macos-alpha-fixture.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
        target_link_libraries(macos_alpha_fixture PRIVATE Qt6::Widgets "-framework AppKit")
        set_target_properties(macos_camera_fixture PROPERTIES OUTPUT_NAME "macos-camera-fixture")
        set_source_files_properties(e2e/macos-camera-fixture.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
        target_link_libraries(macos_camera_fixture PRIVATE "-framework Foundation" "-framework CoreMediaIO" "-framework CoreMedia" "-framework CoreVideo")
        add_executable(test_macos_camera tests/test_macos_camera.cpp)
        add_dependencies(test_macos_camera macos_camera_fixture)
        set_target_properties(test_macos_camera PROPERTIES AUTOMOC ON)
        target_link_libraries(test_macos_camera PRIVATE versus-lib Qt6::Test)
        add_test(NAME MacCameraGate COMMAND test_macos_camera)
        set_tests_properties(MacCameraGate PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=cocoa")
        add_executable(test_macos_output_profiles tests/test_macos_output_profiles.cpp)
        set_target_properties(test_macos_output_profiles PROPERTIES AUTOMOC ON)
        target_link_libraries(test_macos_output_profiles PRIVATE versus-lib Qt6::Test)
        add_test(NAME MacOutputProfileGate COMMAND test_macos_output_profiles)
        add_executable(test_macos_ffmpeg tests/test_macos_ffmpeg.cpp)
        set_target_properties(test_macos_ffmpeg PROPERTIES AUTOMOC ON)
        target_link_libraries(test_macos_ffmpeg PRIVATE versus-lib Qt6::Test)
        add_test(NAME MacFfmpegGate COMMAND test_macos_ffmpeg)
        add_executable(test_macos_audio tests/test_macos_audio.mm)
        add_dependencies(test_macos_audio macos_audio_tone)
        set_target_properties(test_macos_audio PROPERTIES AUTOMOC ON)
        set_source_files_properties(tests/test_macos_audio.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
        target_link_libraries(test_macos_audio PRIVATE versus-lib Qt6::Test "-framework AVFoundation")
        add_test(NAME MacAudioGate COMMAND test_macos_audio)
        set_tests_properties(MacAudioGate PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=cocoa")
        add_executable(test_macos_capture tests/test_macos_capture.mm)
        set_target_properties(test_macos_capture PROPERTIES AUTOMOC ON)
        set_source_files_properties(tests/test_macos_capture.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
        target_link_libraries(test_macos_capture PRIVATE versus-lib Qt6::Test "-framework AppKit")
        add_test(NAME MacCaptureGate COMMAND test_macos_capture)
        set_tests_properties(MacCaptureGate PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=cocoa")
    endif()

    add_executable(test_video_control_snapshot
        tests/test_video_control_snapshot.cpp src/app/peer_operation_executor.cpp)
    target_include_directories(test_video_control_snapshot PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include ${libdatachannel_SOURCE_DIR}/deps/json/include)
    target_link_libraries(test_video_control_snapshot PRIVATE spdlog::spdlog Threads::Threads)
    add_test(NAME VideoControlSnapshotTest COMMAND test_video_control_snapshot)

    add_executable(test_update_checker tests/test_update_checker.cpp
        src/ui/update_checker.cpp include/versus/ui/update_checker.h)
    set_target_properties(test_update_checker PROPERTIES AUTOMOC ON)
    target_include_directories(test_update_checker PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_link_libraries(test_update_checker PRIVATE Qt6::Test Qt6::Network)
    add_test(NAME UpdateCheckerTest COMMAND test_update_checker)
    versus_set_qt_test_environment(UpdateCheckerTest)

    # Test: WindowListWidget
    add_executable(test_window_list_widget tests/test_window_list_widget.cpp)
    set_target_properties(test_window_list_widget PROPERTIES AUTOMOC ON)
    target_link_libraries(test_window_list_widget PRIVATE versus-lib Qt6::Test)
    add_test(NAME WindowListWidgetTest COMMAND test_window_list_widget)
    versus_set_qt_test_environment(WindowListWidgetTest)

    # Test: WindowCapture
    add_executable(test_window_capture tests/test_window_capture.cpp)
    set_target_properties(test_window_capture PROPERTIES AUTOMOC ON)
    target_link_libraries(test_window_capture PRIVATE versus-lib Qt6::Test)
    add_test(NAME WindowCaptureTest COMMAND test_window_capture)
    versus_set_qt_test_environment(WindowCaptureTest)

    add_executable(test_camera_capture tests/test_camera_capture.cpp)
    set_target_properties(test_camera_capture PROPERTIES AUTOMOC ON)
    target_link_libraries(test_camera_capture PRIVATE versus-lib Qt6::Test)
    add_test(NAME CameraCaptureTest COMMAND test_camera_capture)
    versus_set_qt_test_environment(CameraCaptureTest)

    add_executable(test_audio_sample_clock tests/test_audio_sample_clock.cpp)
    target_include_directories(test_audio_sample_clock PRIVATE include)
    add_test(NAME AudioSampleClockGate COMMAND test_audio_sample_clock)

    add_executable(test_audio_format_converter tests/test_audio_format_converter.cpp)
    set_target_properties(test_audio_format_converter PROPERTIES AUTOMOC ON)
    target_link_libraries(test_audio_format_converter PRIVATE versus-lib Qt6::Test)
    add_test(NAME AudioFormatConverterTest COMMAND test_audio_format_converter)
    versus_set_qt_test_environment(AudioFormatConverterTest)

    # Test: OpusEncoder
    add_executable(test_opus_encoder tests/test_opus_encoder.cpp)
    set_target_properties(test_opus_encoder PROPERTIES AUTOMOC ON)
    target_link_libraries(test_opus_encoder PRIVATE versus-lib Qt6::Test)
    add_test(NAME OpusEncoderTest COMMAND test_opus_encoder)
    versus_set_qt_test_environment(OpusEncoderTest)

    # Test: Dual-stream policy
    add_executable(test_dual_stream_policy tests/test_dual_stream_policy.cpp)
    set_target_properties(test_dual_stream_policy PROPERTIES AUTOMOC ON)
    target_link_libraries(test_dual_stream_policy PRIVATE versus-lib Qt6::Test)
    add_test(NAME DualStreamPolicyTest COMMAND test_dual_stream_policy)
    versus_set_qt_test_environment(DualStreamPolicyTest)

    # Gate: external-encoder keyframe dispatch and pending-request policy
    add_executable(test_keyframe_request_policy tests/test_keyframe_request_policy.cpp)
    set_target_properties(test_keyframe_request_policy PROPERTIES AUTOMOC ON)
    target_link_libraries(test_keyframe_request_policy PRIVATE versus-lib Qt6::Test)
    add_test(NAME KeyframeRequestPolicyTest COMMAND test_keyframe_request_policy)
    versus_set_qt_test_environment(KeyframeRequestPolicyTest)

    # Gate: software encoder recovery and anonymous-viewer control policy
    add_executable(test_runtime_recovery_policy tests/test_runtime_recovery_policy.cpp)
    set_target_properties(test_runtime_recovery_policy PROPERTIES AUTOMOC ON)
    target_link_libraries(test_runtime_recovery_policy PRIVATE versus-lib Qt6::Test)
    add_test(NAME RuntimeRecoveryPolicyTest COMMAND test_runtime_recovery_policy)
    versus_set_qt_test_environment(RuntimeRecoveryPolicyTest)

    # Gate: Room Quality request/effect policy and runtime state integrity
    add_executable(test_room_quality_runtime tests/test_room_quality_runtime.cpp)
    set_target_properties(test_room_quality_runtime PROPERTIES AUTOMOC ON)
    target_link_libraries(test_room_quality_runtime PRIVATE versus-lib Qt6::Test)
    add_test(NAME RoomQualityRuntimeTest COMMAND test_room_quality_runtime)
    versus_set_qt_test_environment(RoomQualityRuntimeTest)
    set_tests_properties(RoomQualityRuntimeTest PROPERTIES TIMEOUT 15)

    # Gate: exact temporal pairing for independently encoded primary/alpha media
    add_executable(test_alpha_frame_pairer tests/test_alpha_frame_pairer.cpp)
    set_target_properties(test_alpha_frame_pairer PROPERTIES AUTOMOC ON)
    target_link_libraries(test_alpha_frame_pairer PRIVATE versus-lib Qt6::Test)
    add_test(NAME AlphaFramePairerTest COMMAND test_alpha_frame_pairer)
    versus_set_qt_test_environment(AlphaFramePairerTest)
    set_tests_properties(AlphaFramePairerTest PROPERTIES TIMEOUT 15)

    # Test: VDO signaling helpers
    add_executable(test_vdo_signaling tests/test_vdo_signaling.cpp)
    set_target_properties(test_vdo_signaling PROPERTIES AUTOMOC ON)
    target_link_libraries(test_vdo_signaling PRIVATE versus-lib Qt6::Test)
    add_test(NAME VdoSignalingTest COMMAND test_vdo_signaling)
    versus_set_qt_test_environment(VdoSignalingTest)

    # Gate: callback-safe WebSocket retirement and reconnect lifecycle. This
    # compiles the production signaling source against a contract-faithful
    # test transport instead of linking the normal datachannel target.
    add_executable(test_vdo_signaling_lifecycle
        tests/test_vdo_signaling_lifecycle.cpp
        tests/signaling_lifecycle/fake_websocket.cpp
        src/signaling/vdo_signaling.cpp
        include/versus/signaling/vdo_signaling.h)
    target_include_directories(test_vdo_signaling_lifecycle BEFORE PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/signaling_lifecycle)
    target_include_directories(test_vdo_signaling_lifecycle PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${libdatachannel_SOURCE_DIR}/deps/json/include)
    target_link_libraries(test_vdo_signaling_lifecycle PRIVATE
        Qt6::Core
        Threads::Threads
        spdlog::spdlog
        mbedtls
        mbedx509
        mbedcrypto)
    if(APPLE)
        target_sources(test_vdo_signaling_lifecycle PRIVATE src/platform/macos/network.mm)
        target_link_libraries(test_vdo_signaling_lifecycle PRIVATE Qt6::Network "-framework Foundation")
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_sources(test_vdo_signaling_lifecycle PRIVATE src/platform/linux/network.cpp)
        target_link_libraries(test_vdo_signaling_lifecycle PRIVATE Qt6::Network)
    endif()
    add_test(NAME VdoSignalingLifecycleGate COMMAND test_vdo_signaling_lifecycle)
    versus_set_qt_test_environment(VdoSignalingLifecycleGate)
    # The child finish bounds total 25.4s when every deliberately broken
    # scenario hangs. Startup and post-kill waits can add another 28s, so keep
    # CTest outside the full supervisor bound and preserve its final summary.
    set_tests_properties(VdoSignalingLifecycleGate PROPERTIES TIMEOUT 65)

    # Test: WebRTC client ordering helpers
    add_executable(test_webrtc_client tests/test_webrtc_client.cpp)
    set_target_properties(test_webrtc_client PROPERTIES AUTOMOC ON)
    target_link_libraries(test_webrtc_client PRIVATE versus-lib Qt6::Test)
    add_test(NAME WebRtcClientTest COMMAND test_webrtc_client)
    versus_set_qt_test_environment(WebRtcClientTest)
    # The H.264 and VP9 remote-close cases each allow 45 seconds for ICE teardown.
    # Leave time for both cases and keep a finite bound for transport deadlocks.
    set_tests_properties(WebRtcClientTest PROPERTIES TIMEOUT 150)

    # Test: ICE config helpers
    add_executable(test_ice_config tests/test_ice_config.cpp)
    set_target_properties(test_ice_config PROPERTIES AUTOMOC ON)
    target_link_libraries(test_ice_config PRIVATE versus-lib Qt6::Test)
    # Force textual QtTest output even when CTest is launched from a hidden
    # Windows process so the release instrument can verify exact case totals.
    add_test(NAME IceConfigTest COMMAND test_ice_config -txt)
    versus_set_qt_test_environment(IceConfigTest)

    # Test: StatsPanel
    add_executable(test_stats_panel tests/test_stats_panel.cpp)
    set_target_properties(test_stats_panel PROPERTIES AUTOMOC ON)
    target_link_libraries(test_stats_panel PRIVATE versus-lib Qt6::Test)
    add_test(NAME StatsPanelTest COMMAND test_stats_panel)
    versus_set_qt_test_environment(StatsPanelTest)

    # Test: MainWindow
    add_executable(test_main_window tests/test_main_window.cpp)
    set_target_properties(test_main_window PROPERTIES AUTOMOC ON)
    target_link_libraries(test_main_window PRIVATE versus-lib Qt6::Test)
    add_test(NAME MainWindowTest COMMAND test_main_window)
    versus_set_qt_test_environment(MainWindowTest)
    if(APPLE AND EXISTS "${VERSUS_MAC_FFMPEG_ROOT}/bin/ffmpeg")
        set_property(TEST MainWindowTest APPEND PROPERTY ENVIRONMENT
            "VERSUS_FFMPEG_PATH=${VERSUS_MAC_FFMPEG_ROOT}/bin/ffmpeg")
    endif()

    # Test: LocalControlServer
    add_executable(test_local_control_server tests/test_local_control_server.cpp)
    set_target_properties(test_local_control_server PROPERTIES AUTOMOC ON)
    target_link_libraries(test_local_control_server PRIVATE versus-lib Qt6::Test Qt6::Network)
    add_test(NAME LocalControlServerTest COMMAND test_local_control_server)
    versus_set_qt_test_environment(LocalControlServerTest)

    # Test: crash reporter child-process artifact writing
    if(WIN32)
        add_executable(test_crash_reporter
            tests/test_crash_reporter.cpp
            src/diagnostics/crash_reporter.cpp
            include/versus/diagnostics/crash_reporter.h)
        target_include_directories(test_crash_reporter PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
        target_link_libraries(test_crash_reporter PRIVATE spdlog::spdlog dbghelp)
        add_test(NAME CrashReporterTest COMMAND test_crash_reporter)
    endif()

    add_executable(test_packed_alpha tests/test_packed_alpha.cpp)
    target_link_libraries(test_packed_alpha PRIVATE versus-lib)
    add_test(NAME PackedAlphaGate COMMAND test_packed_alpha)
    versus_set_qt_test_environment(PackedAlphaGate)

    # Benchmark helper: Video encoder real-time throughput/stability probe
    add_executable(bench_video_encoder tests/bench_video_encoder.cpp)
    target_link_libraries(bench_video_encoder PRIVATE versus-lib)

    # Spout validation helper: deterministic RGBA sender for manual and E2E workflows.
    if(WIN32 AND VERSUS_USE_SPOUT AND TARGET SpoutLibrary_static)
        add_executable(test_spout_capture tests/test_spout_capture.cpp)
        set_target_properties(test_spout_capture PROPERTIES AUTOMOC ON)
        target_link_libraries(test_spout_capture PRIVATE versus-lib Qt6::Test SpoutLibrary_static)
        target_include_directories(test_spout_capture PRIVATE ${spout2_SOURCE_DIR}/SPOUTSDK/SpoutLibrary)
        add_test(NAME SpoutCaptureTest COMMAND test_spout_capture)
        versus_set_qt_test_environment(SpoutCaptureTest)

        add_executable(spout_test_sender tests/spout_test_sender.cpp)
        target_link_libraries(spout_test_sender PRIVATE SpoutLibrary_static)
        target_include_directories(spout_test_sender PRIVATE ${spout2_SOURCE_DIR}/SPOUTSDK/SpoutLibrary ${CMAKE_CURRENT_SOURCE_DIR}/include)

        add_executable(ffmpeg_probe_hang_helper tests/ffmpeg_probe_hang_helper.cpp)
        add_executable(ffmpeg_encoder_stall_helper tests/ffmpeg_encoder_stall_helper.cpp)
        add_dependencies(test_spout_capture
            spout_test_sender
            ffmpeg_probe_hang_helper
            ffmpeg_encoder_stall_helper)
    endif()

endif()
