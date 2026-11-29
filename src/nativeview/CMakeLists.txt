# --- obcnativeview: the in-process Scene Editor view (specs/native/view.md) ---------------
# A QWindow with its own QRhi swapchain and render thread, embedded in the
# Scene Editor dock (NV§1 option (a)); the renderer and the controller come
# from obcviewservice (SV). Kept for `--backend native` until S5 (SM§3).
find_package(Qt6 REQUIRED COMPONENTS Widgets Gui GuiPrivate)

add_library(obcnativeview STATIC
    SceneView.cpp       SceneView.h
)
target_include_directories(obcnativeview PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(obcnativeview PUBLIC obcviewservice obcnativetesting obcrender Qt6::Widgets Qt6::Gui PRIVATE Qt6::GuiPrivate)
target_compile_options(obcnativeview PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
