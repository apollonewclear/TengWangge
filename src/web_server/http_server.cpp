#include "web_server/http_server.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>
#include <QUrlQuery>

#include <arpa/inet.h>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <iostream>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <thread>
#include <unistd.h>

namespace tw {
namespace web {
namespace {

constexpr int kMaxHeaderBytes = 64 * 1024;
constexpr int kMaxBodyBytes = 4 * 1024 * 1024; // 4 MiB hard cap
constexpr int kMaxConcurrentWorkers = 32;
constexpr int kMaxConcurrentSse = 12;

bool isLoopbackHostName(const QString &host)
{
    const QString h = host.toLower();
    return h == QLatin1String("127.0.0.1") || h == QLatin1String("localhost")
        || h == QLatin1String("::1") || h == QLatin1String("[::1]");
}

bool constantTimeEquals(const QByteArray &a, const QByteArray &b)
{
    if (a.size() != b.size() || a.isEmpty())
        return false;
    unsigned char diff = 0;
    for (int i = 0; i < a.size(); ++i)
        diff |= static_cast<unsigned char>(a.at(i) ^ b.at(i));
    return diff == 0;
}

} // namespace

QString HttpRequest::queryParam(const QString &key) const
{
    const QUrlQuery q(query);
    return q.queryItemValue(key, QUrl::FullyDecoded);
}

QString HttpRequest::cookie(const QString &name) const
{
    const QString raw = header(QStringLiteral("cookie"));
    if (raw.isEmpty())
        return QString();
    const QStringList parts = raw.split(QLatin1Char(';'), Qt::SkipEmptyParts);
    for (const QString &part : parts) {
        const int eq = part.indexOf(QLatin1Char('='));
        if (eq <= 0)
            continue;
        if (part.left(eq).trimmed() == name)
            return part.mid(eq + 1).trimmed();
    }
    return QString();
}

HttpResponse HttpResponse::json(int code, const QByteArray &jsonBytes)
{
    HttpResponse r;
    r.status = code;
    r.contentType = QStringLiteral("application/json; charset=utf-8");
    r.body = jsonBytes;
    return r;
}

HttpResponse HttpResponse::error(int code, const QString &message)
{
    QJsonObject obj;
    obj.insert(QStringLiteral("ok"), false);
    obj.insert(QStringLiteral("error"), message);
    return json(code, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

HttpResponse HttpResponse::text(int code, const QString &bodyText, const QString &mime)
{
    HttpResponse r;
    r.status = code;
    r.contentType = mime;
    r.body = bodyText.toUtf8();
    return r;
}

HttpServer::HttpServer(QString host, uint16_t port, QString publicDir, QString sessionToken)
    : m_host(std::move(host))
    , m_port(port)
    , m_publicDir(std::move(publicDir))
    , m_sessionToken(std::move(sessionToken))
{
    const QFileInfo fi(m_publicDir);
    m_canonicalPublicDir = fi.canonicalFilePath();
    if (m_canonicalPublicDir.isEmpty())
        m_canonicalPublicDir = QDir::cleanPath(fi.absoluteFilePath());
}

HttpServer::~HttpServer()
{
    stop();
}

void HttpServer::get(const QString &path, RouteHandler handler)
{
    m_getRoutes.insert(path, std::move(handler));
}

void HttpServer::post(const QString &path, RouteHandler handler)
{
    m_postRoutes.insert(path, std::move(handler));
}

void HttpServer::del(const QString &path, RouteHandler handler)
{
    m_deleteRoutes.insert(path, std::move(handler));
}

void HttpServer::delPrefix(const QString &prefix, RouteHandler handler)
{
    m_deletePrefixRoutes.append({prefix, std::move(handler)});
}

void HttpServer::sse(const QString &path, SseHandler handler)
{
    m_sseRoutes.insert(path, std::move(handler));
}

bool HttpServer::isExactLocalOrigin(const QString &origin)
{
    if (origin.isEmpty())
        return false;
    const QUrl url(origin, QUrl::StrictMode);
    if (!url.isValid())
        return false;
    const QString scheme = url.scheme().toLower();
    if (scheme != QLatin1String("http") && scheme != QLatin1String("https"))
        return false;
    if (!url.path().isEmpty() && url.path() != QLatin1String("/"))
        return false;
    if (!url.userInfo().isEmpty() || url.hasQuery() || url.hasFragment())
        return false;
    return isLoopbackHostName(url.host());
}

bool HttpServer::isExactLocalHost(const QString &hostHeader)
{
    if (hostHeader.isEmpty())
        return false;
    const QUrl url(QStringLiteral("http://") + hostHeader, QUrl::StrictMode);
    return url.isValid() && isLoopbackHostName(url.host());
}

QString HttpServer::reasonPhrase(int code)
{
    switch (code) {
    case 200: return QStringLiteral("OK");
    case 204: return QStringLiteral("No Content");
    case 400: return QStringLiteral("Bad Request");
    case 401: return QStringLiteral("Unauthorized");
    case 403: return QStringLiteral("Forbidden");
    case 404: return QStringLiteral("Not Found");
    case 405: return QStringLiteral("Method Not Allowed");
    case 413: return QStringLiteral("Payload Too Large");
    case 429: return QStringLiteral("Too Many Requests");
    case 500: return QStringLiteral("Internal Server Error");
    default: return QStringLiteral("OK");
    }
}

QString HttpServer::mimeForPath(const QString &path)
{
    const QString low = path.toLower();
    if (low.endsWith(QLatin1String(".html"))) return QStringLiteral("text/html; charset=utf-8");
    if (low.endsWith(QLatin1String(".js")) || low.endsWith(QLatin1String(".mjs")))
        return QStringLiteral("application/javascript; charset=utf-8");
    if (low.endsWith(QLatin1String(".css"))) return QStringLiteral("text/css; charset=utf-8");
    if (low.endsWith(QLatin1String(".svg"))) return QStringLiteral("image/svg+xml");
    if (low.endsWith(QLatin1String(".png"))) return QStringLiteral("image/png");
    if (low.endsWith(QLatin1String(".jpg")) || low.endsWith(QLatin1String(".jpeg")))
        return QStringLiteral("image/jpeg");
    if (low.endsWith(QLatin1String(".ico"))) return QStringLiteral("image/x-icon");
    if (low.endsWith(QLatin1String(".json"))) return QStringLiteral("application/json; charset=utf-8");
    if (low.endsWith(QLatin1String(".woff2"))) return QStringLiteral("font/woff2");
    return QStringLiteral("application/octet-stream");
}

void HttpServer::stop()
{
    const bool wasRunning = m_running.exchange(false);
    if (wasRunning || m_listenFd >= 0) {
        if (m_listenFd >= 0) {
            const int fd = m_listenFd;
            m_listenFd = -1;
            ::shutdown(fd, SHUT_RDWR);
            ::close(fd);
        }
    }
}

bool HttpServer::run()
{
    ::signal(SIGPIPE, SIG_IGN);

    m_listenFd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (m_listenFd < 0) {
        std::cerr << "[ERROR] socket() failed: " << std::strerror(errno) << "\n";
        return false;
    }

    int opt = 1;
    ::setsockopt(m_listenFd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(m_port);
    const QByteArray hostBytes = m_host.toUtf8();
    if (m_host.isEmpty() || m_host == QLatin1String("0.0.0.0")) {
        addr.sin_addr.s_addr = INADDR_ANY;
    } else if (::inet_pton(AF_INET, hostBytes.constData(), &addr.sin_addr) != 1) {
        std::cerr << "[ERROR] Invalid IPv4 bind address: " << hostBytes.constData() << "\n";
        ::close(m_listenFd);
        m_listenFd = -1;
        return false;
    }

    if (::bind(m_listenFd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) < 0) {
        std::cerr << "[ERROR] bind(" << hostBytes.constData() << ":" << m_port
                  << ") failed: " << std::strerror(errno) << "\n";
        ::close(m_listenFd);
        m_listenFd = -1;
        return false;
    }

    if (::listen(m_listenFd, 64) < 0) {
        std::cerr << "[ERROR] listen() failed: " << std::strerror(errno) << "\n";
        ::close(m_listenFd);
        m_listenFd = -1;
        return false;
    }

    m_running.store(true);
    std::cout << "[INFO] TengWangge Web Server listening on http://"
              << hostBytes.constData() << ":" << m_port << "\n";
    if (!m_sessionToken.isEmpty()) {
        std::cout << "[INFO] Open in browser: http://" << hostBytes.constData() << ":" << m_port
                  << "/?token=" << m_sessionToken.toStdString() << "\n";
    }
    std::cout << "[INFO] Static UI root: " << m_canonicalPublicDir.toStdString() << "\n";
    std::cout.flush();

    while (m_running.load()) {
        sockaddr_in clientAddr{};
        socklen_t clientLen = sizeof(clientAddr);
        const int clientFd = ::accept(m_listenFd, reinterpret_cast<sockaddr *>(&clientAddr), &clientLen);
        if (clientFd < 0) {
            if (!m_running.load())
                break;
            if (errno == EINTR)
                continue;
            continue;
        }

        if (m_activeWorkers.load() >= kMaxConcurrentWorkers) {
            const QByteArray busy =
                "HTTP/1.1 429 Too Many Requests\r\nContent-Type: application/json\r\n"
                "Connection: close\r\nContent-Length: 32\r\n\r\n{\"error\":\"Too many connections\"}";
            sendAll(clientFd, busy.constData(), static_cast<size_t>(busy.size()));
            ::close(clientFd);
            continue;
        }

        m_activeWorkers.fetch_add(1);
        std::thread([this, clientFd]() {
            handleClient(clientFd);
            ::close(clientFd);
            m_activeWorkers.fetch_sub(1);
        }).detach();
    }

    return true;
}

bool HttpServer::sendAll(int fd, const char *data, size_t len)
{
    size_t sent = 0;
    while (sent < len) {
        const ssize_t n = ::send(fd, data + sent, len - sent, MSG_NOSIGNAL);
        if (n <= 0) {
            if (n < 0 && errno == EINTR)
                continue;
            return false;
        }
        sent += static_cast<size_t>(n);
    }
    return true;
}

void HttpServer::writeSecurityHeaders(QByteArray &hdr, const HttpRequest &req) const
{
    hdr += "X-Content-Type-Options: nosniff\r\n";
    hdr += "X-Frame-Options: DENY\r\n";
    hdr += "Referrer-Policy: no-referrer\r\n";
    hdr += "Content-Security-Policy: default-src 'self'; "
           "style-src 'self' 'unsafe-inline'; "
           "script-src 'self'; "
           "connect-src 'self'; "
           "img-src 'self' data:; "
           "font-src 'self' data:; "
           "object-src 'none'; "
           "frame-ancestors 'none'\r\n";
    hdr += "Cache-Control: no-store\r\n";

    const QString origin = req.header(QStringLiteral("origin"));
    if (isExactLocalOrigin(origin)) {
        hdr += "Access-Control-Allow-Origin: " + origin.toUtf8() + "\r\n";
        hdr += "Access-Control-Allow-Credentials: true\r\n";
        hdr += "Vary: Origin\r\n";
        hdr += "Access-Control-Allow-Methods: GET, POST, DELETE, OPTIONS\r\n";
        hdr += "Access-Control-Allow-Headers: Content-Type, X-TW-Token\r\n";
    }
}

bool HttpServer::isAuthorized(const HttpRequest &req) const
{
    if (m_sessionToken.isEmpty())
        return true;

    const QByteArray expected = m_sessionToken.toUtf8();
    const QByteArray headerTok = req.header(QStringLiteral("x-tw-token")).toUtf8();
    if (constantTimeEquals(headerTok, expected))
        return true;

    const QByteArray cookieTok = req.cookie(QStringLiteral("tw_session")).toUtf8();
    if (constantTimeEquals(cookieTok, expected))
        return true;

    const QByteArray queryTok = req.queryParam(QStringLiteral("token")).toUtf8();
    if (req.method == QLatin1String("GET") && constantTimeEquals(queryTok, expected))
        return true;

    return false;
}

bool HttpServer::readRequest(int clientFd, HttpRequest *req, QString *errCode)
{
    struct timeval tv{};
    tv.tv_sec = 10;
    tv.tv_usec = 0;
    ::setsockopt(clientFd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    QByteArray raw;
    raw.reserve(2048);
    char buf[4096];
    int headerEnd = -1;

    while (headerEnd < 0) {
        const ssize_t n = ::recv(clientFd, buf, sizeof(buf), 0);
        if (n <= 0) {
            if (errCode) *errCode = QStringLiteral("TIMEOUT");
            return false;
        }
        raw.append(buf, static_cast<int>(n));
        if (raw.size() > kMaxHeaderBytes) {
            if (errCode) *errCode = QStringLiteral("HEADER_TOO_LARGE");
            return false;
        }
        headerEnd = raw.indexOf("\r\n\r\n");
    }

    const QByteArray headerPart = raw.left(headerEnd);
    QByteArray bodyPart = raw.mid(headerEnd + 4);

    const QList<QByteArray> lines = headerPart.split('\n');
    if (lines.isEmpty()) {
        if (errCode) *errCode = QStringLiteral("MALFORMED");
        return false;
    }

    const QString firstLine = QString::fromLatin1(lines.first()).trimmed();
    const QStringList reqTokens = firstLine.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (reqTokens.size() < 3) {
        if (errCode) *errCode = QStringLiteral("MALFORMED");
        return false;
    }

    req->method = reqTokens.at(0).toUpper();
    req->rawTarget = reqTokens.at(1);
    const int qpos = req->rawTarget.indexOf(QLatin1Char('?'));
    if (qpos >= 0) {
        req->path = req->rawTarget.left(qpos);
        req->query = req->rawTarget.mid(qpos + 1);
    } else {
        req->path = req->rawTarget;
    }

    for (int i = 1; i < lines.size(); ++i) {
        const QString line = QString::fromLatin1(lines.at(i)).trimmed();
        const int colon = line.indexOf(QLatin1Char(':'));
        if (colon > 0) {
            req->headers.insert(line.left(colon).trimmed().toLower(),
                                line.mid(colon + 1).trimmed());
        }
    }

    int contentLength = 0;
    const QString clStr = req->header(QStringLiteral("content-length"));
    if (!clStr.isEmpty()) {
        bool ok = false;
        const qlonglong parsed = clStr.toLongLong(&ok);
        if (!ok || parsed < 0 || parsed > kMaxBodyBytes) {
            if (errCode) *errCode = QStringLiteral("PAYLOAD_TOO_LARGE");
            return false;
        }
        contentLength = static_cast<int>(parsed);
    }

    while (bodyPart.size() < contentLength) {
        const ssize_t n = ::recv(clientFd, buf, sizeof(buf), 0);
        if (n <= 0) {
            if (errCode) *errCode = QStringLiteral("INCOMPLETE_BODY");
            return false;
        }
        bodyPart.append(buf, static_cast<int>(n));
        if (bodyPart.size() > kMaxBodyBytes) {
            if (errCode) *errCode = QStringLiteral("PAYLOAD_TOO_LARGE");
            return false;
        }
    }

    if (bodyPart.size() > contentLength)
        bodyPart.truncate(contentLength);
    req->body = std::move(bodyPart);
    return true;
}

void HttpServer::writeResponse(int clientFd, const HttpRequest &req, const HttpResponse &res) const
{
    QByteArray hdr;
    hdr.reserve(512);
    hdr += "HTTP/1.1 " + QByteArray::number(res.status) + " "
        + reasonPhrase(res.status).toLatin1() + "\r\n";
    hdr += "Content-Type: " + res.contentType.toUtf8() + "\r\n";
    hdr += "Content-Length: " + QByteArray::number(res.body.size()) + "\r\n";
    hdr += "Connection: close\r\n";
    writeSecurityHeaders(hdr, req);
    for (const auto &kv : res.extraHeaders) {
        hdr += kv.first.toUtf8() + ": " + kv.second.toUtf8() + "\r\n";
    }
    hdr += "\r\n";

    if (sendAll(clientFd, hdr.constData(), static_cast<size_t>(hdr.size())) && !res.body.isEmpty()) {
        sendAll(clientFd, res.body.constData(), static_cast<size_t>(res.body.size()));
    }
}

HttpResponse HttpServer::serveStatic(const QString &reqPath) const
{
    QString rel = QUrl::fromPercentEncoding(reqPath.toUtf8());
    if (rel.contains(QLatin1Char('\0')) || rel.contains(QLatin1Char('\\'))
        || rel.contains(QLatin1String(".."))) {
        return HttpResponse::error(403, QStringLiteral("禁止的路径访问"));
    }
    if (rel.isEmpty() || rel == QLatin1String("/"))
        rel = QStringLiteral("/index.html");
    if (rel.startsWith(QLatin1Char('/')))
        rel = rel.mid(1);

    QFileInfo candidate(QDir(m_canonicalPublicDir).filePath(rel));
    if (!candidate.exists() || !candidate.isFile()) {
        // SPA fallback for client-side routes without file extension
        if (!rel.contains(QLatin1Char('.'))) {
            candidate = QFileInfo(QDir(m_canonicalPublicDir).filePath(QStringLiteral("index.html")));
        }
    }
    if (!candidate.exists() || !candidate.isFile())
        return HttpResponse::error(404, QStringLiteral("静态资源不存在"));

    const QString canonical = candidate.canonicalFilePath();
    const QString prefix = m_canonicalPublicDir.endsWith(QLatin1Char('/'))
        ? m_canonicalPublicDir
        : (m_canonicalPublicDir + QLatin1Char('/'));
    if (canonical != m_canonicalPublicDir && !canonical.startsWith(prefix))
        return HttpResponse::error(403, QStringLiteral("禁止越界静态文件访问"));

    QFile f(canonical);
    if (!f.open(QIODevice::ReadOnly))
        return HttpResponse::error(500, QStringLiteral("无法读取静态资源"));

    HttpResponse res;
    res.status = 200;
    res.contentType = mimeForPath(canonical);
    res.body = f.readAll();
    return res;
}

void HttpServer::handleClient(int clientFd)
{
    HttpRequest req;
    QString errCode;
    if (!readRequest(clientFd, &req, &errCode)) {
        if (errCode == QLatin1String("PAYLOAD_TOO_LARGE")) {
            writeResponse(clientFd, req, HttpResponse::error(413, QStringLiteral("请求体超过 4 MiB 限制")));
        }
        return;
    }

    // DNS rebinding guard when bound to loopback
    const QString hostHdr = req.header(QStringLiteral("host"));
    if (isLoopbackHostName(m_host) && !hostHdr.isEmpty() && !isExactLocalHost(hostHdr)) {
        writeResponse(clientFd, req, HttpResponse::error(403, QStringLiteral("非法的 Host 请求头")));
        return;
    }

    // Strict Origin check when present
    const QString origin = req.header(QStringLiteral("origin"));
    if (!origin.isEmpty() && !isExactLocalOrigin(origin)) {
        writeResponse(clientFd, req, HttpResponse::error(403, QStringLiteral("禁止跨源访问")));
        return;
    }

    if (req.method == QLatin1String("OPTIONS")) {
        HttpResponse r;
        r.status = 204;
        r.contentType = QStringLiteral("text/plain");
        writeResponse(clientFd, req, r);
        return;
    }

    // Handle SSE routes
    if (req.method == QLatin1String("GET") && m_sseRoutes.contains(req.path)) {
        if (!isAuthorized(req)) {
            writeResponse(clientFd, req, HttpResponse::error(401, QStringLiteral("未授权访问，请先通过启动链接鉴权")));
            return;
        }
        if (m_activeSse.load() >= kMaxConcurrentSse) {
            writeResponse(clientFd, req, HttpResponse::error(429, QStringLiteral("SSE 连接数已达上限")));
            return;
        }

        QByteArray hdr;
        hdr += "HTTP/1.1 200 OK\r\n";
        hdr += "Content-Type: text/event-stream; charset=utf-8\r\n";
        hdr += "Connection: keep-alive\r\n";
        hdr += "X-Accel-Buffering: no\r\n";
        writeSecurityHeaders(hdr, req);
        hdr += "\r\n";
        if (!sendAll(clientFd, hdr.constData(), static_cast<size_t>(hdr.size())))
            return;

        m_activeSse.fetch_add(1);
        auto sendFn = [clientFd](const QByteArray &payload) -> bool {
            return sendAll(clientFd, payload.constData(), static_cast<size_t>(payload.size()));
        };
        m_sseRoutes.value(req.path)(req, sendFn, m_running);
        m_activeSse.fetch_sub(1);
        return;
    }

    // API auth guard (health & session exchange are public; all other /api/* require token)
    if (req.path.startsWith(QLatin1String("/api/"))
        && req.path != QLatin1String("/api/health")
        && req.path != QLatin1String("/api/auth/session")) {
        if (!isAuthorized(req)) {
            writeResponse(clientFd, req, HttpResponse::error(401, QStringLiteral("未授权访问，请使用启动地址携带的 Token")));
            return;
        }
    }

    if (req.method == QLatin1String("GET") && m_getRoutes.contains(req.path)) {
        writeResponse(clientFd, req, m_getRoutes.value(req.path)(req));
        return;
    }
    if (req.method == QLatin1String("POST") && m_postRoutes.contains(req.path)) {
        writeResponse(clientFd, req, m_postRoutes.value(req.path)(req));
        return;
    }
    if (req.method == QLatin1String("DELETE")) {
        if (m_deleteRoutes.contains(req.path)) {
            writeResponse(clientFd, req, m_deleteRoutes.value(req.path)(req));
            return;
        }
        for (const auto &entry : m_deletePrefixRoutes) {
            if (req.path.startsWith(entry.first)) {
                writeResponse(clientFd, req, entry.second(req));
                return;
            }
        }
    }

    if (req.path.startsWith(QLatin1String("/api/"))) {
        writeResponse(clientFd, req, HttpResponse::error(404, QStringLiteral("API 接口不存在")));
        return;
    }

    if (req.method == QLatin1String("GET")) {
        HttpResponse res = serveStatic(req.path);
        // Auto-upgrade ?token=... on root page load into HttpOnly SameSite=Strict cookie
        if (res.status == 200 && !m_sessionToken.isEmpty()
            && constantTimeEquals(req.queryParam(QStringLiteral("token")).toUtf8(),
                                  m_sessionToken.toUtf8())) {
            res.extraHeaders.append(
                {QStringLiteral("Set-Cookie"),
                 QStringLiteral("tw_session=%1; Path=/; HttpOnly; SameSite=Strict").arg(m_sessionToken)});
        }
        writeResponse(clientFd, req, res);
        return;
    }

    writeResponse(clientFd, req, HttpResponse::error(405, QStringLiteral("不支持的 HTTP 方法")));
}

} // namespace web
} // namespace tw
