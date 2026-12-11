// The OBC Database's HTTP/1.1 server (specs/db/web.md WEB§2, daemon.md D§6) is the
// shared obchttp server (src/http/HttpServer.h), also used by OBC Control's REST API.
#pragma once

#include "http/HttpServer.h"

namespace obc::db {
using HttpServer = obc::http::HttpServer;
using HttpRequest = obc::http::HttpRequest;
using HttpResponse = obc::http::HttpResponse;
} // namespace obc::db
