#pragma once

#include "web_server/http_server.h"

#include <QString>

namespace tw {
namespace web {

struct ServerContext
{
    QString dataDir;
    QString sessionToken;
    QString startTimeIso;
    qint64 startEpochMs = 0;
};

void registerApiRoutes(HttpServer &server, const ServerContext &ctx);

} // namespace web
} // namespace tw
