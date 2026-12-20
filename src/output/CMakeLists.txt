# --- obcoutput: the outputs of the program channel (specs/output/outputs.md) ------
# O1: the window output (windowed / full screen on a chosen monitor, its own
# swapchain on the program render thread's QRhi). O4: the SRT and RTMP stream
# outputs (FFmpeg, linked dynamically from the system; without its development
# files the stream output is built disabled and says so at run time).
# Other outputs plug in here on the same program::Output interface.
find_package(Qt6 REQUIRED COMPONENTS Gui GuiPrivate ShaderTools)

add_library(obcoutput STATIC
    WindowOutput.cpp    WindowOutput.h
    StreamOutput.cpp    StreamOutput.h
    DisplayOutput.cpp   DisplayOutput.h
    DrmLease.cpp        DrmLease.h
    DisplayWin.cpp      DisplayWin.h
)
target_include_directories(obcoutput PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(obcoutput PUBLIC obcprogram obcvideocodec Qt6::Gui PRIVATE Qt6::GuiPrivate)

# FFmpeg and OBC_HAVE_FFMPEG come with obcvideocodec (the encoder selection is shared, S6).

qt_add_shaders(obcoutput "obcoutput_shaders"
    PREFIX "/obcoutput"
    GLSL "430,310es"
    HLSL 50
    MSL 12
    FILES
        shaders/window.vert
        shaders/window.frag
        shaders/display.frag
)
target_compile_options(obcoutput PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)

# OO§7: display outputs on a connector leased from the Wayland compositor (Linux): needs
# libwayland-client, libdrm and wayland-scanner; without them the output is built disabled
# and says so at run time.
set(OBC_HAVE_DRM_LEASE 0)
if(UNIX AND NOT APPLE)
    find_package(PkgConfig QUIET)
    find_program(OBC_WAYLAND_SCANNER wayland-scanner)
    if(PkgConfig_FOUND AND OBC_WAYLAND_SCANNER)
        pkg_check_modules(OBC_DRM_LEASE QUIET IMPORTED_TARGET wayland-client libdrm)
        if(OBC_DRM_LEASE_FOUND)
            set(OBC_HAVE_DRM_LEASE 1)
            set(_xml ${CMAKE_CURRENT_SOURCE_DIR}/protocols/drm-lease-v1.xml)
            set(_gen ${CMAKE_CURRENT_BINARY_DIR}/drm-lease)
            file(MAKE_DIRECTORY ${_gen})
            add_custom_command(OUTPUT ${_gen}/drm-lease-v1-client.h ${_gen}/drm-lease-v1-protocol.c
                COMMAND ${OBC_WAYLAND_SCANNER} client-header ${_xml} ${_gen}/drm-lease-v1-client.h
                COMMAND ${OBC_WAYLAND_SCANNER} private-code ${_xml} ${_gen}/drm-lease-v1-protocol.c
                DEPENDS ${_xml} VERBATIM)
            add_library(obcdrmleaseproto STATIC ${_gen}/drm-lease-v1-protocol.c ${_gen}/drm-lease-v1-client.h)
            set_target_properties(obcdrmleaseproto PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF POSITION_INDEPENDENT_CODE ON)
            target_include_directories(obcdrmleaseproto PUBLIC ${_gen})
            target_link_libraries(obcdrmleaseproto PUBLIC PkgConfig::OBC_DRM_LEASE)
            target_link_libraries(obcoutput PRIVATE obcdrmleaseproto)
            # OO§7.2: the root helper that takes a monitor from the desktop (started with pkexec).
            add_executable(obc-display-helper helper/obc-display-helper.cpp)
            set_target_properties(obc-display-helper PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
            target_compile_options(obc-display-helper PRIVATE -Wall -Wextra)
        endif()
    endif()
endif()
# OO§7.7: a display's picture drawn on the card into scan-out buffers from GBM; without
# libgbm the display output copies the picture through the CPU.
set(OBC_HAVE_GBM 0)
if(OBC_HAVE_DRM_LEASE)
    pkg_check_modules(OBC_GBM QUIET IMPORTED_TARGET gbm)
    if(OBC_GBM_FOUND)
        set(OBC_HAVE_GBM 1)
        target_link_libraries(obcoutput PRIVATE PkgConfig::OBC_GBM)
    endif()
endif()
# OO§7.8: display outputs on Windows (Windows.Devices.Display.Core): needs the C++/WinRT
# headers, from the toolchain or from an installed Windows SDK (the newest one found).
set(OBC_HAVE_WIN_DISPLAY 0)
if(WIN32)
    file(GLOB _obc_kits "C:/Program Files (x86)/Windows Kits/10/Include/*/cppwinrt")
    list(SORT _obc_kits COMPARE NATURAL ORDER DESCENDING)
    find_path(OBC_CPPWINRT_INCLUDE winrt/Windows.Devices.Display.Core.h HINTS ${_obc_kits})
    if(OBC_CPPWINRT_INCLUDE)
        set(OBC_HAVE_WIN_DISPLAY 1)
        # Only this file sees the headers (they are not the toolchain's own).
        set_source_files_properties(DisplayWin.cpp PROPERTIES
            INCLUDE_DIRECTORIES "${OBC_CPPWINRT_INCLUDE}"
            COMPILE_OPTIONS "-Wno-unknown-pragmas"
            SKIP_UNITY_BUILD_INCLUSION ON)
        target_link_libraries(obcoutput PRIVATE d3d11 dxgi ole32 oleaut32 runtimeobject)
    endif()
endif()
target_compile_definitions(obcoutput PRIVATE OBC_HAVE_DRM_LEASE=${OBC_HAVE_DRM_LEASE} OBC_HAVE_GBM=${OBC_HAVE_GBM} OBC_HAVE_WIN_DISPLAY=${OBC_HAVE_WIN_DISPLAY})
message(STATUS "OBC display outputs (DRM lease): ${OBC_HAVE_DRM_LEASE}, drawn on the card (GBM): ${OBC_HAVE_GBM}, Windows displays: ${OBC_HAVE_WIN_DISPLAY}")
