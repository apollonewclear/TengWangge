#include "core/app_info.h"
#include "core/data_paths.h"
#include "web_server/api_router.h"
#include "web_server/http_server.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QRandomGenerator>

#include <csignal>
#include <iostream>

namespace {

tw::web::HttpServer *g_server = nullptr;

void handleSignal(int)
{
    if (g_server)
        g_server->stop();
}

QString generateSessionToken()
{
    QByteArray raw(32, Qt::Uninitialized);
    QRandomGenerator *rng = QRandomGenerator::system();
    for (int i = 0; i < raw.size(); i += 4) {
        const quint32 v = rng->generate();
        raw[i] = static_cast<char>((v >> 24) & 0xFF);
        raw[i + 1] = static_cast<char>((v >> 16) & 0xFF);
        raw[i + 2] = static_cast<char>((v >> 8) & 0xFF);
        raw[i + 3] = static_cast<char>(v & 0xFF);
    }
    return QString::fromLatin1(raw.toHex());
}

QString resolvePublicDir(const QString &explicitDir)
{
    if (!explicitDir.isEmpty())
        return explicitDir;
    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
        QDir(appDir).absoluteFilePath(QStringLiteral("../share/tengwangge/web")),
        QDir(appDir).absoluteFilePath(QStringLiteral("web")),
        QDir::current().absoluteFilePath(QStringLiteral("web/dist")),
    };
    for (const QString &c : candidates) {
        if (QFileInfo(QDir(c).filePath(QStringLiteral("index.html"))).isFile())
            return c;
    }
    return candidates.last();
}

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    app.setApplicationName(tw::AppInfo::internalName());
    app.setApplicationVersion(tw::AppInfo::version());

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("滕王阁（TengWangge）轻量本地 C++17 Web 服务"));
    parser.addHelpOption();
    parser.addVersionOption();

    QCommandLineOption hostOpt(QStringLiteral("host"), QStringLiteral("绑定地址（默认 127.0.0.1）"),
                               QStringLiteral("ip"), QStringLiteral("127.0.0.1"));
    QCommandLineOption portOpt(QStringLiteral("port"), QStringLiteral("监听端口（默认 8088）"),
                               QStringLiteral("port"), QStringLiteral("8088"));
    QCommandLineOption pubOpt(QStringLiteral("public-dir"), QStringLiteral("前端静态资源目录（web/dist）"),
                              QStringLiteral("dir"));
    QCommandLineOption noAuthOpt(QStringLiteral("no-auth"),
                                 QStringLiteral("仅限本地调试：关闭启动随机 Token 鉴权"));
    parser.addOption(hostOpt);
    parser.addOption(portOpt);
    parser.addOption(pubOpt);
    parser.addOption(noAuthOpt);
    parser.process(app);

    const QString host = parser.value(hostOpt).trimmed();
    bool portOk = false;
    const int portNum = parser.value(portOpt).toInt(&portOk);
    if (!portOk || portNum < 1 || portNum > 65535) {
        std::cerr << "[ERROR] Invalid port number\n";
        return 1;
    }

    const tw::DataPaths paths = tw::DataPaths::standard();
    const QString dataErr = tw::DataPaths::rootProblem(paths.root());
    if (!dataErr.isEmpty()) {
        std::cerr << "[ERROR] " << dataErr.toStdString() << "\n";
        return 1;
    }

    const QString publicDir = resolvePublicDir(parser.value(pubOpt).trimmed());
    const QString token = parser.isSet(noAuthOpt) ? QString() : generateSessionToken();

    tw::web::ServerContext ctx;
    ctx.dataPaths = paths;
    ctx.dataDir = paths.root();
    ctx.sessionToken = token;
    ctx.startEpochMs = QDateTime::currentMSecsSinceEpoch();
    ctx.startTimeIso = QDateTime::currentDateTime().toString(Qt::ISODate);

    tw::web::HttpServer server(host, static_cast<uint16_t>(portNum), publicDir, token);
    tw::web::registerApiRoutes(server, ctx);

    g_server = &server;
    std::signal(SIGINT, handleSignal);
    std::signal(SIGTERM, handleSignal);

    const bool ok = server.run();
    g_server = nullptr;
    return ok ? 0 : 1;
}
