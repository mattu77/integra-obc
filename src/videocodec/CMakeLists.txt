# --- obcvideocodec: FFmpeg video encoders / decoders shared by the renderer's -------
# stream outputs (specs/output/outputs.md OO§5, O4) and the encoded view stream of
# remote renderers (specs/native/split/view-transport.md SV§9, S6): the encoder
# selection NVENC → VAAPI → software, the view stream encoder (H.264 + lossless QOI
# stills) and its decoder for the editor. FFmpeg is linked dynamically from the
# system; without its development files the library builds with OBC_HAVE_FFMPEG = 0
# (stream outputs disabled, the view stream sends lossless stills only).
find_package(Qt6 REQUIRED COMPONENTS Core Gui)

option(OBC_WITH_FFMPEG "SRT / RTMP stream outputs and the encoded view stream through the system FFmpeg (O4, S6)" ON)

add_library(obcvideocodec STATIC
    VideoEncoder.cpp VideoEncoder.h
    ViewStream.cpp   ViewStream.h
    PostWriter.cpp   PostWriter.h
)
target_include_directories(obcvideocodec PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(obcvideocodec PUBLIC Qt6::Core Qt6::Gui)

set(OBC_HAVE_FFMPEG 0)
if(OBC_WITH_FFMPEG)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(OBC_FFMPEG QUIET IMPORTED_TARGET libavformat libavcodec libavutil libswscale)
    endif()
    if(OBC_FFMPEG_FOUND)
        set(OBC_HAVE_FFMPEG 1)
        target_link_libraries(obcvideocodec PUBLIC PkgConfig::OBC_FFMPEG)
        message(STATUS "obcvideocodec: FFmpeg libavformat ${OBC_FFMPEG_libavformat_VERSION}, libavcodec ${OBC_FFMPEG_libavcodec_VERSION}")
    else()
        message(STATUS "obcvideocodec: FFmpeg development files not found (Fedora: ffmpeg-devel or ffmpeg-free-devel; Debian/Ubuntu: "
                       "libavformat-dev libavcodec-dev libavutil-dev libswscale-dev): SRT / RTMP outputs disabled, view stream lossless only")
    endif()
endif()
target_compile_definitions(obcvideocodec PUBLIC OBC_HAVE_FFMPEG=${OBC_HAVE_FFMPEG})
target_compile_options(obcvideocodec PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
