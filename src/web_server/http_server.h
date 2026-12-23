#pragma once

#include <QByteArray>
#include <QHash>
#include <QString>

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>

namespace tw {
namespace web {

struct HttpRequest
{
    QString method;
    QString rawTarget;
    QString path;
    QString query;
    QHash<QString, QString> headers; // lowercase keys
    QByteArray body;

    QString header(const QString &lowerKey) const
    {
        return headers.value(lowerKey);
    }

    QString queryParam(const QString &key) const;
    QString cookie(const QString &name) const;
};

struct HttpResponse
{
    int status = 200;
    QString contentType = QStringLiteral("application/json; charset=utf-8");
    QByteArray body;
    QVector<QPair<QString, QString>> extraHeaders;

    static HttpResponse json(int code, const QByteArray &jsonBytes);
    static HttpResponse error(int code, const QString &message);
    static HttpResponse text(int code, const QString &bodyText,
                             const QString &mime = QStringLiteral("text/plain; charset=utf-8"));
};

using RouteHandler = std::function<HttpResponse(const HttpRequest &)>;
using SseHandler = std::function<void(const HttpRequest &,
                                      const std::function<bool(const QByteArray &)> &sendEvent,
                                      const std::atomic<bool> &running)>;

class HttpServer
{
public:
    HttpServer(QString host, uint16_t port, QString publicDir, QString sessionToken);
    ~HttpServer();

    HttpServer(const HttpServer &) = delete;
    HttpServer &operator=(const HttpServer &) = delete;

    void get(const QString &path, RouteHandler handler);
    void post(const QString &path, RouteHandler handler);
    void del(const QString &path, RouteHandler handler);
    void delPrefix(const QString &prefix, RouteHandler handler);
    void sse(const QString &path, SseHandler handler);

    bool run();
    void stop();
    bool isRunning() const { return m_running.load(); }

    static bool isExactLocalOrigin(const QString &origin);
    static bool isExactLocalHost(const QString &hostHeader);

private:
    void handleClient(int clientFd);
    bool readRequest(int clientFd, HttpRequest *req, QString *errCode);
    void writeResponse(int clientFd, const HttpRequest &req, const HttpResponse &res) const;
    void writeSecurityHeaders(QByteArray &hdr, const HttpRequest &req) const;
    HttpResponse serveStatic(const QString &reqPath) const;
    bool isAuthorized(const HttpRequest &req) const;
    static bool sendAll(int fd, const char *data, size_t len);
    static QString mimeForPath(const QString &path);
    static QString reasonPhrase(int code);

    QString m_host;
    uint16_t m_port = 8088;
    QString m_publicDir;
    QString m_canonicalPublicDir;
    QString m_sessionToken;

    int m_listenFd = -1;
    std::atomic<bool> m_running{false};
    std::atomic<int> m_activeWorkers{0};
    std::atomic<int> m_activeSse{0};

    QHash<QString, RouteHandler> m_getRoutes;
    QHash<QString, RouteHandler> m_postRoutes;
    QHash<QString, RouteHandler> m_deleteRoutes;
    QVector<QPair<QString, RouteHandler>> m_deletePrefixRoutes;
    QHash<QString, SseHandler> m_sseRoutes;
};

} // namespace web
} // namespace tw
