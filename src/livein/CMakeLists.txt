# --- obclivein: the sources of the Live channels (specs/render/live-sources.md, an OBC
# extension): FFmpeg decoding of capture devices (libavdevice: V4L2 / DirectShow, and
# lavfi for tests), network streams and files into render::live. FFmpeg is optional
# as for the outputs (src/videocodec); without libavdevice, device sources are disabled
# with a clear status line.
find_package(Qt6 REQUIRED COMPONENTS Core Gui Network)

add_library(obclivein STATIC LiveSources.cpp LiveSources.h FfmpegCommon.cpp FfmpegCommon.h ClipPlayers.cpp ClipPlayers.h ClipControl.cpp ClipControl.h)
target_include_directories(obclivein PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(obclivein PUBLIC obcrender Qt6::Core Qt6::Gui Qt6::Network)

set(OBC_LIVEIN_FFMPEG 0)
set(OBC_LIVEIN_AVDEVICE 0)
if(OBC_WITH_FFMPEG)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(OBC_LIVEIN_AV QUIET IMPORTED_TARGET libavformat libavcodec libavutil libswscale)
        pkg_check_modules(OBC_LIVEIN_AVDEV QUIET IMPORTED_TARGET libavdevice)
    endif()
    if(OBC_LIVEIN_AV_FOUND)
        set(OBC_LIVEIN_FFMPEG 1)
        target_link_libraries(obclivein PRIVATE PkgConfig::OBC_LIVEIN_AV)
        if(OBC_LIVEIN_AVDEV_FOUND)
            set(OBC_LIVEIN_AVDEVICE 1)
            target_link_libraries(obclivein PRIVATE PkgConfig::OBC_LIVEIN_AVDEV)
            message(STATUS "obclivein: FFmpeg with libavdevice ${OBC_LIVEIN_AVDEV_VERSION}: devices and lavfi sources")
        else()
            message(STATUS "obclivein: libavdevice not found (Fedora: ffmpeg-devel / libavdevice-free-devel; Debian/Ubuntu: libavdevice-dev; "
                           "MSYS2: mingw-w64-ucrt-x86_64-ffmpeg): capture device sources disabled")
        endif()
    else()
        message(STATUS "obclivein: FFmpeg development files not found: Live sources disabled")
    endif()
endif()
target_compile_definitions(obclivein PRIVATE OBC_HAVE_FFMPEG=${OBC_LIVEIN_FFMPEG} OBC_HAVE_AVDEVICE=${OBC_LIVEIN_AVDEVICE})
target_compile_options(obclivein PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
