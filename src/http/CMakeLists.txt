# --- obchttp: a small HTTP/1.1 server on QTcpServer (QSslServer for HTTPS) ---
# Shared by the OBC Database's web interface and API (specs/db/web.md WEB§2) and
# OBC Control's REST API (specs/control/README.md CT§8). Qt Core + Network only;
# Qt HttpServer is not used (not packaged everywhere OBC builds).
add_library(obchttp STATIC HttpServer.cpp HttpServer.h)
target_include_directories(obchttp PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(obchttp PUBLIC Qt6::Core Qt6::Network)
target_compile_options(obchttp PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
