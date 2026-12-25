# --- obccontrol: OBC Control's core (specs/control/README.md CT§1.3): project model,
# engines and channels, the per-engine command connections, action execution, the REST API
# and the web operator panel (notes C4).
# Core + Network only, so a web panel or a CLI can reuse it (no widgets).
add_library(obccontrol STATIC
    ControlProject.cpp   ControlProject.h
    ControlLayout.cpp    ControlLayout.h
    ActionCommands.cpp   ActionCommands.h
    EngineSetup.cpp      EngineSetup.h
    EngineConnection.cpp EngineConnection.h
    ControlExecutor.cpp  ControlExecutor.h
    TemplateFields.cpp   TemplateFields.h
    TlTemplate.cpp       TlTemplate.h
    Playlist.cpp         Playlist.h
    SceneQueries.cpp     SceneQueries.h
    TileFields.cpp       TileFields.h
    LivePreview.cpp      LivePreview.h
    RestServer.cpp       RestServer.h
    WebPanel.cpp         WebPanel.h
    DatabaseProjects.cpp DatabaseProjects.h
    ${PROJECT_SOURCE_DIR}/src/platform/XdgDirs.h
    # Notes C4: the web operator panel's page, styles and scripts.
    ${PROJECT_SOURCE_DIR}/resources/controlweb.qrc
)
set_target_properties(obccontrol PROPERTIES AUTORCC ON)
target_include_directories(obccontrol PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} PRIVATE ${PROJECT_SOURCE_DIR}/src)
# obchttp: the HTTP/1.1 server of the REST API (CT§8), shared with the OBC Database.
# obcghclient: the asset-server client for projects in the OBC Database (notes C3c).
target_link_libraries(obccontrol PUBLIC obchttp obcghclient Qt6::Core Qt6::Network)
target_compile_options(obccontrol PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
