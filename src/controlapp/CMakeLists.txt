# obc-control: OBC Control's window (specs/control/README.md CT§6) on the obccontrol core.
# The widgets are a library of their own so that tst_control_gui drives the same window.
add_library(obccontrolui STATIC
    ControlWindow.cpp ControlWindow.h
    ControlDocShots.cpp
    ActionCanvas.cpp  ActionCanvas.h
    ActionForm.cpp    ActionForm.h
    EnginesDialog.cpp EnginesDialog.h
    DatabaseSession.cpp DatabaseSession.h
    AssetPickerDialog.cpp AssetPickerDialog.h
    ScenePathEdit.cpp ScenePathEdit.h
    ContainerPick.cpp ContainerPick.h
    TemplateFieldsForm.cpp TemplateFieldsForm.h
    RestDialog.cpp    RestDialog.h
    PlaylistView.cpp  PlaylistView.h
    DragValue.cpp     DragValue.h
    ${PROJECT_SOURCE_DIR}/resources/control.qrc
)
set_target_properties(obccontrolui PROPERTIES AUTORCC ON)
target_include_directories(obccontrolui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src/app ${PROJECT_SOURCE_DIR}/src)
target_compile_options(obccontrolui PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
# obcassetui: the editor's theme, icons and asset-server login / folder models.
target_link_libraries(obccontrolui PUBLIC obccontrol obcassetui Qt6::Widgets Qt6::Svg)

qt_add_executable(obc-control WIN32 MACOSX_BUNDLE main.cpp)
if(WIN32)
    enable_language(RC)
    target_sources(obc-control PRIVATE ${PROJECT_SOURCE_DIR}/packaging/windows/obc-control.rc)
endif()
if(APPLE)
    # Its own application bundle (packaging/build-macos.sh renames it "OBC Control.app").
    set(OBC_CONTROL_ICNS ${PROJECT_SOURCE_DIR}/packaging/macos/obc-control.icns)
    target_sources(obc-control PRIVATE ${OBC_CONTROL_ICNS})
    set_source_files_properties(${OBC_CONTROL_ICNS} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    set_target_properties(obc-control PROPERTIES
        MACOSX_BUNDLE_BUNDLE_NAME "OBC Control"
        MACOSX_BUNDLE_GUI_IDENTIFIER fun.integra.obc-control
        MACOSX_BUNDLE_ICON_FILE obc-control.icns
        MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
        MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
        MACOSX_BUNDLE_COPYRIGHT "INTEGRA Mateusz Ryczko, GPL-3.0-only")
endif()
set_target_properties(obc-control PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
target_compile_definitions(obc-control PRIVATE OBC_VERSION="${PROJECT_VERSION}")
target_compile_options(obc-control PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
target_link_libraries(obc-control PRIVATE obccontrolui)
