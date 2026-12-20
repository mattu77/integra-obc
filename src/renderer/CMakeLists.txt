# --- obc-renderer: the renderer process (specs/output/outputs.md OO§6, specs/native/split/) ---
# Qt Widgets only for the console window (SC§2); headless with the offscreen platform.
add_library(obcrendererapp STATIC
    RendererConfig.cpp  RendererConfig.h
    RendererApp.cpp     RendererApp.h
    RendererDocShots.cpp
    GuiController.cpp   GuiController.h
    PostController.cpp  PostController.h
)
target_include_directories(obcrendererapp PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(obcrendererapp PUBLIC obcprogram obcoutput obcserver obcnative obccore obcpluginhost obcconsole obcviewservice obcvideocodec obclivein Qt6::Gui Qt6::Widgets Qt6::Network Qt6::Svg PRIVATE Qt6::GuiPrivate)
target_compile_definitions(obcrendererapp PRIVATE OBC_APP_VERSION="${PROJECT_VERSION}")
target_compile_options(obcrendererapp PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)

add_executable(obc-renderer WIN32 main.cpp ${PROJECT_SOURCE_DIR}/resources/renderer.qrc)
set_target_properties(obc-renderer PROPERTIES AUTORCC ON)
if(WIN32)
    enable_language(RC)
    target_sources(obc-renderer PRIVATE ${PROJECT_SOURCE_DIR}/packaging/windows/obc-renderer.rc)
    target_link_libraries(obc-renderer PRIVATE winmm) # timeBeginPeriod
endif()
target_link_libraries(obc-renderer PRIVATE obcrendererapp)
if(APPLE)
    target_link_libraries(obc-renderer PRIVATE "-framework Foundation" objc) # NSProcessInfo (App Nap)
endif()
target_compile_definitions(obc-renderer PRIVATE OBC_APP_VERSION="${PROJECT_VERSION}")
target_compile_options(obc-renderer PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
set_target_properties(obc-renderer PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
