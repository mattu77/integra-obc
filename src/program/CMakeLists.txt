# --- obcprogram: the program channel (specs/output/: timing.md, outputs.md) -------
# Layers fed by the interpreter, the program render thread with its clock, the
# compose pass, the output interface and the capture consumer, and the 6100
# command semantics on the interpreter (ProgramController). Qt Gui + the QRhi
# private API, no widgets.
find_package(Qt6 REQUIRED COMPONENTS Gui GuiPrivate ShaderTools)

add_library(obcprogram STATIC
    VideoFormat.cpp       VideoFormat.h
    ProgramClock.cpp      ProgramClock.h
    ProgramStats.cpp      ProgramStats.h
    Output.h
    Realtime.cpp          Realtime.h
    LayerRenderer.cpp     LayerRenderer.h
    ProgramChannel.cpp    ProgramChannel.h
    ProgramController.cpp ProgramController.h
    GfxPorts.cpp GfxPorts.h
    Feedback.cpp          Feedback.h
    PreviewRenderer.cpp   PreviewRenderer.h
)
target_include_directories(obcprogram PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(obcprogram PUBLIC obcnative obcrender obcserver Qt6::Gui PRIVATE Qt6::GuiPrivate)
if(WIN32)
    target_link_libraries(obcprogram PRIVATE avrt setupapi) # MMCSS, the GPU's NUMA node (Realtime.cpp)
endif()
qt_add_shaders(obcprogram "obcprogram_shaders"
    PREFIX "/obcprogram"
    GLSL "430,310es"
    HLSL 50
    MSL 12
    FILES
        shaders/compose.vert
        shaders/compose.frag
        shaders/nv12.frag
)
target_compile_definitions(obcprogram PRIVATE OBC_APP_VERSION="${PROJECT_VERSION}")
target_compile_options(obcprogram PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
