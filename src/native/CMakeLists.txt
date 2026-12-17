# --- obcnative: the native backend (specs/native/) ------------------------------
# The command interpreter, the scene runtime over obccodec SceneData, persistence
# through the hub client, the feeds to the native view. Qt Core / Gui only (no
# widgets): the view widget is registered by the application (N§3).
add_library(obcnative STATIC
    ViewFeed.cpp        ViewFeed.h
    SceneMirror.cpp     SceneMirror.h
    Runtime.cpp         Runtime.h
    Templates.cpp       Templates.h
    Catalog.cpp         Catalog.h
    AssetStore.cpp      AssetStore.h
    HubAssetStore.cpp
    Interpreter.cpp     Interpreter.h
    Format.cpp          Format.h
    Elements.cpp        Elements.h
    Model.cpp           Model.h
    Props.cpp           Props.h
    V4Scene.h
    Commands.cpp        Commands.h
    CmdLive.cpp CmdDynamicTexture.cpp CmdClip.cpp ClipPlayerControl.h
    CmdGfx.cpp GfxChannels.cpp GfxChannels.h
    CmdImageChannel.cpp
    CmdMain.cpp
    CmdScene.cpp
    CmdCamera.cpp
    CmdScreen.cpp
    CmdTree.cpp
    CmdProps.cpp
    CmdSlots.cpp
    CmdBuiltinsV4.cpp
    CmdGlobalBuiltins.cpp
    CmdUndo.cpp
    CmdScript.cpp
    CmdAction.cpp
    CmdStage.cpp
    CmdChannel.cpp
    CmdPlugin.cpp
    CmdClassicText.cpp
    ClassicText.cpp     ClassicText.h
    V4Text.cpp          V4Text.h
    CmdAssets.cpp
    CmdGeometry.cpp
    CmdFbxImport.cpp
    CmdFonts.cpp
    FbxImport.cpp
    FbxImport.h
    CmdExport.cpp
    ExportMesh.cpp      ExportMesh.h
    FbxExport.cpp       FbxExport.h
    ObjExport.cpp       ObjExport.h
    CmdMaterial.cpp
    CmdMaterialAssets.cpp
    CmdMerge.cpp
    Merged.cpp
    Merged.h
    Stage.cpp           Stage.h
    CmdArchive.cpp
    Persistence.cpp     Persistence.h
    Thumbnails.cpp      Thumbnails.h
    ScriptBridge.cpp    ScriptBridge.h
    ScriptObjects.cpp
    Views.cpp           Views.h
    BenchScenes.cpp     BenchScenes.h
    BenchTraffic.cpp    BenchTraffic.h
    Memory.cpp          Memory.h
    native.qrc
)
set_target_properties(obcnative PROPERTIES AUTORCC ON)
# The engine-recorded templates and catalogue (not in the public tree); without them
# OwnTemplates / OwnCatalog provide OBC's own.
if(OBC_ENGINE_DATA)
    target_sources(obcnative PRIVATE native_engine.qrc)
    target_compile_definitions(obcnative PUBLIC OBC_ENGINE_DATA=1)
else()
    target_sources(obcnative PRIVATE
        OwnCatalog.cpp      OwnCatalog.h
        OwnTemplates.cpp    OwnTemplates.h)
endif()
target_include_directories(obcnative PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(obcnative PUBLIC obccore obccodec obcghasset obcrender obcscript Qt6::Gui Qt6::Network)
target_compile_definitions(obcnative PRIVATE OBC_VERSION="${PROJECT_VERSION}")
target_compile_options(obcnative PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)

# --- obcnativetesting: the in-process harness (SM§4.3) ---------------------------
# NativeBackend answers the editor's command language in process. Test and tool
# support only (interpreter unit tests, the corpus reference run, benchmarks);
# obc-editor never links it (SA24).
add_library(obcnativetesting STATIC testing/NativeBackend.cpp testing/NativeBackend.h)
target_link_libraries(obcnativetesting PUBLIC obcnative obclivein)
target_compile_options(obcnativetesting PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
