set(OBC_PLATFORM_SOURCES
    ../platform/EngineHost.h
    ../platform/EngineHostFactory.cpp
)
if(UNIX AND NOT APPLE)
    find_library(OBC_XCB_LIB xcb REQUIRED)
    list(APPEND OBC_PLATFORM_SOURCES
        ../platform/linux/LinuxEngineHost.cpp
        ../platform/linux/LinuxEngineHost.h)
endif()

# --- obcassetui: the dark theme / icon lookup and the asset-server widgets shared by
# OBC Editor and OBC Control (specs/control/README.md CT§6): the server's folder tree
# and file models, the login dialog with its saved settings, the Save Scene dialog,
# the About box and the update check (one version for every program of the package).
# Widgets + the asset-server client only; the icons come from the program's .qrc.
add_library(obcassetui STATIC
    Theme.cpp Theme.h
    ControlHandoff.cpp ControlHandoff.h
    AboutDialog.cpp AboutDialog.h
    UpdateCheck.cpp UpdateCheck.h
    DragMime.h
    assets/ServerTreeModel.cpp assets/ServerTreeModel.h
    assets/AssetItemsModel.cpp assets/AssetItemsModel.h
    dialogs/AssetServerDialogs.cpp dialogs/AssetServerDialogs.h
)
target_include_directories(obcassetui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(obcassetui PUBLIC obcghclient obchelp Qt6::Widgets Qt6::Svg Qt6::Network)
target_compile_definitions(obcassetui PRIVATE OBC_VERSION="${PROJECT_VERSION}")
target_compile_options(obcassetui PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)

qt_add_executable(obc-editor WIN32 MACOSX_BUNDLE
    main.cpp
    MainWindow.cpp MainWindow.h MainWindowOnAir.cpp MainWindowDocShots.cpp
    OnAirPage.cpp OnAirPage.h
    PostPage.cpp PostPage.h
    EngineController.cpp EngineController.h
    SceneLoadBusy.cpp SceneLoadBusy.h
    EngineBackend.cpp EngineBackend.h
    RemoteFiles.cpp RemoteFiles.h
    EngineSelection.cpp EngineSelection.h
    ProcessLauncher.cpp ProcessLauncher.h
    BackendSelection.cpp BackendSelection.h
    TopBar.cpp TopBar.h
    Widgets.cpp Widgets.h
    OverflowRow.cpp OverflowRow.h
    SelfTest.cpp SelfTest.h
    docks/SceneTreeDock.cpp docks/SceneTreeDock.h
    docks/TreeIcons.cpp docks/TreeIcons.h
    docks/PluginOverlay.cpp docks/PluginOverlay.h
    docks/SceneEditorDock.cpp docks/SceneEditorDock.h
    docks/PreviewDock.cpp docks/PreviewDock.h
    docks/RendererConsoleDock.cpp docks/RendererConsoleDock.h
    docks/TransitionLogicDock.cpp docks/TransitionLogicDock.h
    docks/PropertyPanels.cpp docks/PropertyPanels.h
    props/PropWidgets.cpp props/PropWidgets.h
    props/CurveEditors.cpp props/CurveEditors.h
    props/EditorForm.cpp props/EditorForm.h
    props/EditorPages.cpp props/EditorPages.h
    props/ClassicTextEditor.cpp props/ClassicTextEditor.h
    props/TextV4Editor.cpp props/TextV4Editor.h
    props/ScreenSection.cpp props/ScreenSection.h
    PropSelfTest.cpp PropSelfTest.h
    AnimSelfTest.cpp AnimSelfTest.h
    props/KeyButton.cpp props/KeyButton.h
    stage/StageView.cpp stage/StageView.h
    stage/StageDock.cpp stage/StageDock.h
    stage/StageController.cpp stage/StageController.h
    stage/PlaybackBar.cpp stage/PlaybackBar.h
    docks/PluginsDock.cpp docks/PluginsDock.h
    docks/AssetViewDock.cpp docks/AssetViewDock.h
    dialogs/SnapshotDialog.cpp dialogs/SnapshotDialog.h
    m6/HistoryDock.cpp m6/HistoryDock.h
    m6/ScriptEditorDock.cpp m6/ScriptEditorDock.h
    m6/SceneOverviewDock.cpp m6/SceneOverviewDock.h
    m6/FontManagementDock.cpp m6/FontManagementDock.h
    m6/MediaAssetsPanel.cpp m6/MediaAssetsPanel.h
    m6/CommunicationPage.cpp m6/CommunicationPage.h
    m6/LiveInputsPage.cpp m6/VideoOutputPage.cpp m6/VideoOutputPage.h m6/ClipControls.cpp m6/ClipPlayersPage.cpp m6/LiveInputsPage.h
    m6/SubscenePage.cpp m6/SubscenePage.h
    m6/DatabasePage.cpp m6/DatabasePage.h
    m6/M6Dialogs.cpp m6/M6Dialogs.h
    m6/OutputFormatsPage.cpp m6/OutputFormatsPage.h
    M6SelfTest.cpp M6SelfTest.h
    ${OBC_PLATFORM_SOURCES}
    ${PROJECT_SOURCE_DIR}/resources/icons.qrc
)
if(WIN32)
    enable_language(RC)
    target_sources(obc-editor PRIVATE ${PROJECT_SOURCE_DIR}/packaging/windows/obc-editor.rc)
endif()
if(APPLE)
    # The application bundle (packaging/build-macos.sh renames it "OBC Editor.app").
    set(OBC_EDITOR_ICNS ${PROJECT_SOURCE_DIR}/packaging/macos/obc-editor.icns)
    target_sources(obc-editor PRIVATE ${OBC_EDITOR_ICNS})
    set_source_files_properties(${OBC_EDITOR_ICNS} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    set_target_properties(obc-editor PROPERTIES
        MACOSX_BUNDLE_BUNDLE_NAME "OBC Editor"
        MACOSX_BUNDLE_GUI_IDENTIFIER fun.integra.obc-editor
        MACOSX_BUNDLE_ICON_FILE obc-editor.icns
        MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
        MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
        MACOSX_BUNDLE_COPYRIGHT "INTEGRA Mateusz Ryczko, GPL-3.0-only")
endif()

set_target_properties(obc-editor PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    AUTORCC ON)
target_include_directories(obc-editor PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
target_compile_definitions(obc-editor PRIVATE OBC_VERSION="${PROJECT_VERSION}")
target_compile_options(obc-editor PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
# SM§1 / SA24: GUI only — no interpreter, scene, render, program, output or
# server code; the view is presented by obcviewclient. tests/CheckEditorLinks.cmake
# (test obc_editor_links) walks this target's link graph.
target_link_libraries(obc-editor PRIVATE
    obccore
    obcassetui
    obcviewclient
    obchelp
    Qt6::Widgets Qt6::Svg
    ${OBC_ADS_TARGET})
if(UNIX AND NOT APPLE)
    target_link_libraries(obc-editor PRIVATE ${OBC_XCB_LIB})
endif()
