# --- obcdb: OBC Database (specs/db), a Graphic Hub compatible asset server ---
# Qt Core + Network + Sql (QSQLITE); reuses obcgiop (CDR/GIOP/IOR), obcghclient
# (import-hub) and obccodec (.vdb blobs, .via archives). No GUI dependency.
find_package(Qt6 REQUIRED COMPONENTS Sql)

add_library(obcdb STATIC
    DbTypes.h
    DbPlatform.cpp    DbPlatform.h
    DbConfig.cpp      DbConfig.h
    DbStore.cpp       DbStore.h
    DbHql.cpp         DbHql.h
    DbRecords.cpp     DbRecords.h
    DbServer.cpp      DbServer.h
    DbProtocol.cpp    DbOpInventory.inc
    DbImport.cpp      DbImport.h
    DbStoreAdmin.cpp
    DbStoreMaint.cpp
    DbJobs.cpp        DbJobs.h
    DbBackup.cpp      DbBackup.h
    DbExport.cpp      DbExport.h
    DbHubImport.cpp   DbHubImport.h
    DbHttp.h
    DbWeb.cpp         DbWeb.h       DbWebPrivate.h
    DbWebApi.cpp
    DbControl.cpp     DbControl.h
    DbService.cpp     DbService.h
)
if(WIN32)
    # D§7.3 the Service Control Manager; the control pipe's DACL; the tray's UAC.
    target_sources(obcdb PRIVATE DbServiceWin.cpp)
    target_link_libraries(obcdb PRIVATE advapi32 shell32 ws2_32 psapi)
endif()
# Web interface (specs/db/web.md): plain HTML/CSS/JS compiled in as resources.
qt_add_resources(obcdb "obcdb_web"
    PREFIX "/obcdb/web"
    BASE web
    FILES web/index.html web/app.js web/style.css web/icon.svg web/icons.svg
)
target_compile_definitions(obcdb PUBLIC OBC_DB_VERSION="${PROJECT_VERSION}")
target_include_directories(obcdb PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/..)
# obcghclient: the asset-server client for the read-only import-hub (ST§8.1);
# obchttp: the HTTP server (shared with OBC Control's REST API).
target_link_libraries(obcdb PUBLIC obchttp obcgiop obcghclient obccodec obcmanual Qt6::Core Qt6::Network Qt6::Sql)
target_compile_options(obcdb PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)

add_executable(obc-db main.cpp)
target_link_libraries(obc-db PRIVATE obcdb)
# The demo content `obc-db init --demo` puts into a new database: one archive, compiled in.
qt_add_resources(obc-db "obcdb_demo"
    PREFIX "/obcdb"
    BASE ${PROJECT_SOURCE_DIR}/resources/db
    FILES ${PROJECT_SOURCE_DIR}/resources/db/demo.via
)
target_compile_definitions(obc-db PRIVATE OBC_VERSION="${PROJECT_VERSION}")
target_compile_definitions(obcdb PRIVATE OBC_VERSION="${PROJECT_VERSION}") # the import record of DbImport
target_compile_options(obc-db PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)

# --- obc-db-tray: the tray icon (specs/db/tray.md, milestone DB5) ---
# obcdbtraylogic = state machine, service-mode/command selection, autostart
# (Qt Core; unit-tested with fakes); obc-db-tray = Qt Widgets QSystemTrayIcon
# (StatusNotifierItem through Qt's D-Bus tray on KDE Plasma). Built next to
# obc-db, which it finds as its sibling.
add_library(obcdbtraylogic STATIC tray/TrayLogic.cpp tray/TrayLogic.h)
target_include_directories(obcdbtraylogic PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tray)
target_link_libraries(obcdbtraylogic PUBLIC Qt6::Core)
target_compile_options(obcdbtraylogic PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)

add_executable(obc-db-tray tray/main.cpp tray/TrayApp.cpp tray/TrayApp.h tray/TrayDocShots.cpp)
qt_add_resources(obc-db-tray "obcdbtray_icons"
    PREFIX "/obcdbtray"
    BASE tray
    FILES tray/icons/running.svg tray/icons/readonly.svg tray/icons/degraded.svg tray/icons/stopped.svg
          tray/icons/busy-0.svg tray/icons/busy-1.svg tray/icons/error.svg
)
target_link_libraries(obc-db-tray PRIVATE obcdbtraylogic obcdb obchelp Qt6::Widgets Qt6::Svg)
# A tray has no console window (stdout still works when redirected: --headless, tests).
set_target_properties(obc-db-tray PROPERTIES WIN32_EXECUTABLE ON)
if(WIN32)
    enable_language(RC)
    target_sources(obc-db-tray PRIVATE ${PROJECT_SOURCE_DIR}/packaging/windows/obc-db-tray.rc)
endif()
target_compile_definitions(obc-db-tray PRIVATE OBC_VERSION="${PROJECT_VERSION}")
target_compile_options(obc-db-tray PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
