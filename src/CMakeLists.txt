# --- obcgiop: CDR/GIOP/IOR codec, operation table, record blobs, BiDir GIOP
# connection (specs/protocol/gh-corba.md). Shared by the asset-server client
# (obccore, src/gh/AssetServerClient) and the OBC Database server (src/db).
add_library(obcgiop STATIC
    gh/GhUuid.cpp             gh/GhUuid.h
    gh/Cdr.cpp                gh/Cdr.h
    gh/Giop.cpp               gh/Giop.h
    gh/GhOperations.cpp       gh/GhOperations.h
    gh/GhRecords.cpp          gh/GhRecords.h
    gh/GhError.h
    gh/GiopConnection.cpp     gh/GiopConnection.h
)
target_include_directories(obcgiop PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(obcgiop PUBLIC Qt6::Core Qt6::Network)
target_compile_options(obcgiop PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)

# --- obcghclient: the asynchronous asset-server client (Core + Network only),
# shared by obccore (the editor) and obc-db's read-only import-hub (specs/db).
add_library(obcghclient STATIC
    gh/AssetServerClient.cpp  gh/AssetServerClient.h
    gh/AssetServerFiles.cpp   gh/GhFiles.h gh/GhAsync.h
)
target_include_directories(obcghclient PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(obcghclient PUBLIC obcgiop Qt6::Core Qt6::Network)
target_compile_options(obcghclient PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)

# --- obccore: engine protocol + models (no widgets) -------------------------
add_library(obccore STATIC
    engine/ReplyParser.cpp engine/ReplyParser.h
    engine/CommandBackend.cpp engine/CommandBackend.h
    engine/EngineLink.cpp     engine/EngineLink.h
    engine/BinaryLink.cpp     engine/BinaryLink.h
    engine/SceneCloseSequence.cpp engine/SceneCloseSequence.h
    model/SceneTree.cpp       model/SceneTree.h
    model/PluginCatalog.cpp   model/PluginCatalog.h
    model/TreeCommands.cpp    model/TreeCommands.h
    model/SceneSession.cpp    model/SceneSession.h
    model/PropertyValues.cpp  model/PropertyValues.h
    model/PluginParams.cpp    model/PluginParams.h
    model/PropertyModel.cpp   model/PropertyModel.h
    model/PropertyEditors.cpp model/PropertyEditors.h
    model/ScreenTransform.cpp model/ScreenTransform.h
    model/PluginEditorModel.cpp model/PluginEditorModel.h
    model/PluginPageLayout.cpp model/PluginPageLayout.h
    model/PropertyRefresher.cpp model/PropertyRefresher.h
    model/AnimTime.cpp        model/AnimTime.h
    model/StageData.cpp       model/StageData.h
    model/AnimationIndex.cpp  model/AnimationIndex.h
    model/AnimFields.cpp      model/AnimFields.h
    model/StageFields.cpp     model/StageFields.h
    model/StageSession.cpp    model/StageSession.h
    model/Playback.cpp        model/Playback.h
    model/SceneLifecycle.cpp  model/SceneLifecycle.h
    model/ScriptSession.cpp   model/ScriptSession.h
    model/SubsceneSession.cpp model/SubsceneSession.h
    model/ArchiveSession.cpp  model/ArchiveSession.h
    model/FileImport.cpp      model/FileImport.h
    model/FontManagement.cpp  model/FontManagement.h
    model/ImageExport.cpp     model/ImageExport.h
    model/AssetExport.cpp     model/AssetExport.h
    model/EngineConfig.cpp    model/EngineConfig.h
    model/MediaAssets.cpp     model/MediaAssets.h
    model/TransitionLogic.cpp model/TransitionLogic.h
)
target_include_directories(obccore PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(obccore PUBLIC obcgiop obcghclient Qt6::Core Qt6::Network Qt6::Gui)
target_compile_options(obccore PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)

add_subdirectory(codec)
# The HTTP/1.1 server of the OBC Database and OBC Control's REST API.
add_subdirectory(http)
# The user manual in the programs: its location, the context-help ids and the help viewer.
add_subdirectory(help)
# OBC Database (specs/db): obcdb library + obc-db executable.
add_subdirectory(db)

# --- obcghasset: asset-server files <-> obccodec items (no widgets) -------------
add_library(obcghasset STATIC gh/GhAsset.cpp gh/GhAsset.h)
target_link_libraries(obcghasset PUBLIC obccore obccodec)
target_compile_definitions(obcghasset PRIVATE OBC_VERSION="${PROJECT_VERSION}")
target_compile_options(obcghasset PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
add_subdirectory(script)
add_subdirectory(pluginhost)
add_subdirectory(render)
add_subdirectory(native)
add_subdirectory(videocodec)
add_subdirectory(livein)
add_subdirectory(viewchannel)
add_subdirectory(viewservice)
add_subdirectory(viewclient)
add_subdirectory(nativeview)
add_subdirectory(server)
add_subdirectory(program)
add_subdirectory(output)
add_subdirectory(console)
add_subdirectory(renderer)
add_subdirectory(app)
add_subdirectory(control)
add_subdirectory(controlapp)
