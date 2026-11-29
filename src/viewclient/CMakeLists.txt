# --- obcviewclient: the editor side of the cross-process view (SV§3, §4, §5) --------------
# The view channel client and SurfaceView (a QWindow with its own QRhi that
# presents the renderer's shared frames and forwards input). No scene code:
# obc-editor links this, never obcviewservice (SA24).
find_package(Qt6 REQUIRED COMPONENTS Widgets Gui GuiPrivate)

add_library(obcviewclient STATIC
    ViewChannelClient.cpp ViewChannelClient.h
    SurfaceView.cpp       SurfaceView.h
)
target_include_directories(obcviewclient PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(obcviewclient PUBLIC obcviewchannel obcvideocodec Qt6::Widgets Qt6::Gui PRIVATE Qt6::GuiPrivate)
target_compile_options(obcviewclient PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
