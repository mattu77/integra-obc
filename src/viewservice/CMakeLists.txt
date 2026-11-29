# --- obcviewservice: the renderer side of the editor views (SV§2, §3, §5) ---------------
# The view renderer (scene pass + overlays, from obcnativeview), the view
# controller (picking, gizmo, navigation, shortcuts) and the view service
# (the view channel's server, one view render thread, shared buffers).
find_package(Qt6 REQUIRED COMPONENTS Gui GuiPrivate ShaderTools)

add_library(obcviewservice STATIC
    ViewGeometry.cpp    ViewGeometry.h
    ViewRenderer.cpp    ViewRenderer.h
    SceneSources.cpp    SceneSources.h
    ViewController.cpp  ViewController.h
    ViewService.cpp     ViewService.h
    OffscreenAsync.cpp  OffscreenAsync.h
    # The 2DRibbon editor overlay / interactive mode (specs/plugins/2dribbon.md PRB§7, §8), with
    # the plugin's own curve source (standard C++ only; no plugin target is linked, SA24).
    RibbonEdit.cpp      RibbonEdit.h
    ${PROJECT_SOURCE_DIR}/plugins/common/ribbon/RibbonMath.cpp
    ${PROJECT_SOURCE_DIR}/plugins/common/ribbon/RibbonMath.h
)
set_source_files_properties(${PROJECT_SOURCE_DIR}/plugins/common/ribbon/RibbonMath.cpp PROPERTIES
    COMPILE_OPTIONS "$<$<CXX_COMPILER_ID:GNU,Clang>:-ffp-contract=off>" SKIP_AUTOMOC ON)
target_include_directories(obcviewservice PUBLIC ${PROJECT_SOURCE_DIR}/plugins/common)
target_include_directories(obcviewservice PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(obcviewservice PUBLIC obcnative obcrender obcviewchannel obcvideocodec Qt6::Gui PRIVATE Qt6::GuiPrivate)
qt_add_shaders(obcviewservice "obcviewservice_shaders"
    PREFIX "/obcviewservice"
    GLSL "120,150,300es,330"
    HLSL 50
    MSL 12
    FILES
        shaders/composite.vert
        shaders/composite.frag
        shaders/overlay.vert
        shaders/overlay.frag
)
target_compile_options(obcviewservice PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
