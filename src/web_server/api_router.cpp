#include "web_server/api_router.h"

#include "core/app_info.h"
#include "core/process_env.h"
#include "tools/compare/compare_engine.h"
#include "tools/compare/remote_compare.h"
#include "tools/core_analyze_high/launch.h"
#include "tools/core_analyze_high/triage.h"
#include "tools/deploy/deploy_engine.h"
#include "tools/filter_unique_high/bounded_tree.h"
#include "tools/filter_unique_high/term_list.h"
#include "tools/param_check_high/notation.h"

#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStorageInfo>
#include <QSysInfo>
#include <QUuid>

#include <atomic>
#include <chrono>
#include <csignal>
#include <mutex>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

namespace tw {
namespace web {
namespace {

QByteArray toCompactJson(const QJsonObject &obj)
{
    return QJsonDocument(obj).toJson(QJsonDocument::Compact);
}

bool parseJsonBody(const HttpRequest &req, QJsonObject *out, QString *errOut)
{
    QJsonParseError pe{};
    const QJsonDocument doc = QJsonDocument::fromJson(req.body, &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
        if (errOut)
            *errOut = QStringLiteral("无效的 JSON 请求体: %1").arg(pe.errorString());
        return false;
    }
    *out = doc.object();
    return true;
}

QString readFirstLine(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return QString();
    return QString::fromUtf8(f.readLine()).trimmed();
}

// ============================================================================
// 实时系统指标采样（/proc/stat, /proc/meminfo, /proc/uptime, /proc/loadavg）
// ============================================================================

struct CpuState
{
    std::mutex mu;
    quint64 prevIdle = 0;
    quint64 prevTotal = 0;
    double lastPct = 0.0;
};

CpuState &cpuState()
{
    static CpuState s;
    return s;
}

double sampleCpuPercent()
{
    const QString line = readFirstLine(QStringLiteral("/proc/stat"));
    if (!line.startsWith(QLatin1String("cpu ")))
        return 0.0;
    const QStringList parts = line.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (parts.size() < 5)
        return 0.0;

    quint64 idle = parts.at(4).toULongLong();
    if (parts.size() > 5)
        idle += parts.at(5).toULongLong();
    quint64 total = 0;
    for (int i = 1; i < parts.size(); ++i)
        total += parts.at(i).toULongLong();

    CpuState &st = cpuState();
    std::lock_guard<std::mutex> lock(st.mu);
    if (st.prevTotal > 0 && total > st.prevTotal) {
        const quint64 dTotal = total - st.prevTotal;
        const quint64 dIdle = (idle >= st.prevIdle) ? (idle - st.prevIdle) : 0;
        st.lastPct = qBound(0.0, 100.0 * static_cast<double>(dTotal - dIdle) / static_cast<double>(dTotal), 100.0);
    }
    st.prevIdle = idle;
    st.prevTotal = total;
    return st.lastPct;
}

QJsonObject buildSysinfoSnapshot(const ServerContext &ctx)
{
    const double cpuPct = sampleCpuPercent();

    quint64 memTotalKb = 0;
    quint64 memAvailKb = 0;
    {
        QFile f(QStringLiteral("/proc/meminfo"));
        if (f.open(QIODevice::ReadOnly | QIODevice::Text)) {
            while (!f.atEnd()) {
                const QString line = QString::fromUtf8(f.readLine());
                if (line.startsWith(QLatin1String("MemTotal:"))) {
                    const QStringList p = line.split(QLatin1Char(' '), Qt::SkipEmptyParts);
                    if (p.size() >= 2) memTotalKb = p.at(1).toULongLong();
                } else if (line.startsWith(QLatin1String("MemAvailable:"))) {
                    const QStringList p = line.split(QLatin1Char(' '), Qt::SkipEmptyParts);
                    if (p.size() >= 2) memAvailKb = p.at(1).toULongLong();
                }
            }
        }
    }
    const quint64 memUsedKb = (memTotalKb >= memAvailKb) ? (memTotalKb - memAvailKb) : 0;
    const double memPct = memTotalKb > 0
        ? (100.0 * static_cast<double>(memUsedKb) / static_cast<double>(memTotalKb))
        : 0.0;

    const QStorageInfo rootDisk = QStorageInfo::root();
    const qint64 diskTotal = rootDisk.bytesTotal();
    const qint64 diskAvail = rootDisk.bytesAvailable();
    const qint64 diskUsed = qMax<qint64>(0, diskTotal - diskAvail);
    const double diskPct = diskTotal > 0
        ? (100.0 * static_cast<double>(diskUsed) / static_cast<double>(diskTotal))
        : 0.0;

    double uptimeSec = 0.0;
    {
        const QString up = readFirstLine(QStringLiteral("/proc/uptime"));
        const QStringList p = up.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (!p.isEmpty()) uptimeSec = p.at(0).toDouble();
    }

    QString loadAvg = readFirstLine(QStringLiteral("/proc/loadavg"));
    {
        const QStringList p = loadAvg.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (p.size() >= 3)
            loadAvg = QStringLiteral("%1 / %2 / %3").arg(p.at(0), p.at(1), p.at(2));
    }

    QJsonArray nics;
    const QDir netDir(QStringLiteral("/sys/class/net"));
    if (netDir.exists()) {
        for (const QString &name : netDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            QJsonObject nic;
            nic.insert(QStringLiteral("name"), name);
            nic.insert(QStringLiteral("state"),
                       readFirstLine(QStringLiteral("/sys/class/net/%1/operstate").arg(name)));
            nic.insert(QStringLiteral("mac"),
                       readFirstLine(QStringLiteral("/sys/class/net/%1/address").arg(name)));
            nics.append(nic);
        }
    }

    QJsonObject obj;
    obj.insert(QStringLiteral("ok"), true);
    obj.insert(QStringLiteral("timestamp"), QDateTime::currentDateTime().toString(Qt::ISODate));
    obj.insert(QStringLiteral("cpuPercent"), qRound(cpuPct * 10.0) / 10.0);
    obj.insert(QStringLiteral("memPercent"), qRound(memPct * 10.0) / 10.0);
    obj.insert(QStringLiteral("memUsedBytes"), static_cast<qint64>(memUsedKb * 1024ULL));
    obj.insert(QStringLiteral("memTotalBytes"), static_cast<qint64>(memTotalKb * 1024ULL));
    obj.insert(QStringLiteral("diskPercent"), qRound(diskPct * 10.0) / 10.0);
    obj.insert(QStringLiteral("diskUsedBytes"), diskUsed);
    obj.insert(QStringLiteral("diskTotalBytes"), diskTotal);
    obj.insert(QStringLiteral("uptimeSeconds"), uptimeSec);
    obj.insert(QStringLiteral("loadAvg"), loadAvg);
    obj.insert(QStringLiteral("hostName"), QSysInfo::machineHostName());
    obj.insert(QStringLiteral("osName"), QSysInfo::prettyProductName());
    obj.insert(QStringLiteral("kernelType"), QSysInfo::kernelType());
    obj.insert(QStringLiteral("kernelVersion"), QSysInfo::kernelVersion());
    obj.insert(QStringLiteral("cpuArch"), QSysInfo::currentCpuArchitecture());
    obj.insert(QStringLiteral("qtVersion"), QString::fromLatin1(qVersion()));
    obj.insert(QStringLiteral("appVersion"), AppInfo::version());
    obj.insert(QStringLiteral("user"), tw::dep::currentSystemUser());
    obj.insert(QStringLiteral("dataDir"), ctx.dataDir);
    obj.insert(QStringLiteral("nics"), nics);
    return obj;
}

// ============================================================================
// 自定义脚本持久化（与桌面版共用 scripts.json / history.json，权限 0600）
// ============================================================================

std::mutex &scriptsMutex()
{
    static std::mutex m;
    return m;
}

QString scriptsDirPath(const ServerContext &ctx)
{
    // 与 Qt 桌面版「自定义脚本」共用 <root>/tools/custom-scripts/（0700）
    QString err;
    const QString d = ctx.dataPaths.toolDataDir(QStringLiteral("custom-scripts"), &err);
    if (!d.isEmpty())
        return d;
    const QString fallback = QDir(ctx.dataDir).filePath(QStringLiteral("tools/custom-scripts"));
    QDir().mkpath(fallback);
    ::chmod(fallback.toUtf8().constData(), 0700);
    return fallback;
}

QString deployDataDirPath(const ServerContext &ctx)
{
    // 与 Qt 桌面版「平台部署」共用 <root>/tools/deploy/（0700）
    QString err;
    const QString d = ctx.dataPaths.toolDataDir(QStringLiteral("deploy"), &err);
    if (!d.isEmpty())
        return d;
    const QString fallback = QDir(ctx.dataDir).filePath(QStringLiteral("tools/deploy"));
    QDir().mkpath(fallback);
    ::chmod(fallback.toUtf8().constData(), 0700);
    return fallback;
}

QJsonArray loadScriptsArray(const ServerContext &ctx)
{
    const QString path = QDir(scriptsDirPath(ctx)).filePath(QStringLiteral("scripts.json"));
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        // Seed 2 helpful built-in examples if empty
        QJsonArray seed;
        QJsonObject s1;
        s1.insert(QStringLiteral("id"), QStringLiteral("env-health-check"));
        s1.insert(QStringLiteral("name"), QStringLiteral("主机环境快速巡检"));
        s1.insert(QStringLiteral("category"), QStringLiteral("巡检"));
        s1.insert(QStringLiteral("runner"), QStringLiteral("bash"));
        s1.insert(QStringLiteral("description"), QStringLiteral("输出主机名、内核、内存与根分区余量"));
        s1.insert(QStringLiteral("inlineCode"),
                  QStringLiteral("#!/usr/bin/env bash\nset -euo pipefail\necho \"=== 主机: $(hostname) ===\"\nuname -a\ndf -h /\n"));
        s1.insert(QStringLiteral("timeoutSec"), 30);
        seed.append(s1);

        QJsonObject s2;
        s2.insert(QStringLiteral("id"), QStringLiteral("python-sys-json"));
        s2.insert(QStringLiteral("name"), QStringLiteral("Python3 运行态摘要"));
        s2.insert(QStringLiteral("category"), QStringLiteral("诊断"));
        s2.insert(QStringLiteral("runner"), QStringLiteral("python3"));
        s2.insert(QStringLiteral("description"), QStringLiteral("使用 Python3 输出结构化系统环境信息"));
        s2.insert(QStringLiteral("inlineCode"),
                  QStringLiteral("import json, os, platform\nprint(json.dumps({'node': platform.node(), 'arch': platform.machine(), 'pid': os.getpid()}, ensure_ascii=False, indent=2))\n"));
        s2.insert(QStringLiteral("timeoutSec"), 30);
        seed.append(s2);
        return seed;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (doc.isArray())
        return doc.array();
    if (doc.isObject() && doc.object().value(QStringLiteral("scripts")).isArray())
        return doc.object().value(QStringLiteral("scripts")).toArray();
    return QJsonArray();
}

bool saveScriptsArray(const ServerContext &ctx, const QJsonArray &arr, QString *errOut)
{
    const QString path = QDir(scriptsDirPath(ctx)).filePath(QStringLiteral("scripts.json"));
    QSaveFile sf(path);
    if (!sf.open(QIODevice::WriteOnly)) {
        if (errOut) *errOut = sf.errorString();
        return false;
    }
    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("scripts"), arr);
    sf.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!sf.commit()) {
        if (errOut) *errOut = sf.errorString();
        return false;
    }
    ::chmod(path.toUtf8().constData(), 0600);
    return true;
}

QJsonArray loadScriptHistory(const ServerContext &ctx)
{
    const QString path = QDir(scriptsDirPath(ctx)).filePath(QStringLiteral("history.json"));
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return QJsonArray();
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (doc.isArray())
        return doc.array();
    if (doc.isObject() && doc.object().value(QStringLiteral("history")).isArray())
        return doc.object().value(QStringLiteral("history")).toArray();
    return QJsonArray();
}

void appendScriptHistory(const ServerContext &ctx, const QJsonObject &record)
{
    QJsonArray hist = loadScriptHistory(ctx);
    hist.prepend(record);
    while (hist.size() > 30)
        hist.removeLast();
    const QString path = QDir(scriptsDirPath(ctx)).filePath(QStringLiteral("history.json"));
    QSaveFile sf(path);
    if (sf.open(QIODevice::WriteOnly)) {
        QJsonObject root;
        root.insert(QStringLiteral("history"), hist);
        sf.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
        if (sf.commit())
            ::chmod(path.toUtf8().constData(), 0600);
    }
}

// ============================================================================
// 参数检查 AST 递归转 JSON
// ============================================================================

QJsonObject nodeToJson(const tw::Node *node, int depth = 0)
{
    QJsonObject obj;
    if (!node)
        return obj;
    obj.insert(QStringLiteral("kind"), tw::nodeKindCaption(node->kind));
    obj.insert(QStringLiteral("label"), tw::nodeLabel(node));
    obj.insert(QStringLiteral("value"), tw::displayedValue(node));
    obj.insert(QStringLiteral("line"), node->line);
    obj.insert(QStringLiteral("column"), node->column);
    if (depth < 16 && !node->children.empty()) {
        QJsonArray kids;
        for (const auto &ch : node->children) {
            if (ch->kind == tw::NodeKind::Blank)
                continue;
            kids.append(nodeToJson(ch.get(), depth + 1));
        }
        if (!kids.isEmpty())
            obj.insert(QStringLiteral("children"), kids);
    }
    return obj;
}

// ============================================================================
// 部署方案序列化
// ============================================================================

QJsonObject planToSummaryJson(const tw::dep::DeployPlan &plan)
{
    const QVector<tw::dep::FlattenedStep> flat = tw::dep::flattenPlanSteps(plan);
    QJsonArray stepsArr;
    for (const auto &fs : flat) {
        QJsonObject so;
        so.insert(QStringLiteral("flatIndex"), fs.flatIndex);
        so.insert(QStringLiteral("hierarchyNo"), fs.hierarchyNo);
        so.insert(QStringLiteral("groupPath"), fs.groupPath);
        so.insert(QStringLiteral("topGroupName"), fs.topGroupName);
        so.insert(QStringLiteral("id"), fs.step.id);
        so.insert(QStringLiteral("name"), fs.step.name);
        so.insert(QStringLiteral("type"), tw::dep::stepTypeName(fs.step.type));
        so.insert(QStringLiteral("typeCode"), static_cast<int>(fs.step.type));
        so.insert(QStringLiteral("enabled"), fs.effectiveEnabled);
        so.insert(QStringLiteral("sourcePath"), fs.step.sourcePath);
        so.insert(QStringLiteral("targetPath"), fs.step.targetPath);
        so.insert(QStringLiteral("runAsUser"), fs.step.runAsUser);
        so.insert(QStringLiteral("configRuleCount"), fs.step.configRules.size());
        stepsArr.append(so);
    }

    QJsonArray varsArr;
    for (const auto &v : plan.variables) {
        QJsonObject vo;
        vo.insert(QStringLiteral("key"), v.key);
        vo.insert(QStringLiteral("value"), v.value);
        vo.insert(QStringLiteral("description"), v.note);
        varsArr.append(vo);
    }

    QJsonObject po;
    po.insert(QStringLiteral("id"), plan.id);
    po.insert(QStringLiteral("name"), plan.name);
    po.insert(QStringLiteral("description"), plan.description);
    po.insert(QStringLiteral("autoBackup"), plan.autoBackup);
    po.insert(QStringLiteral("stepCount"), flat.size());
    po.insert(QStringLiteral("variables"), varsArr);
    po.insert(QStringLiteral("steps"), stepsArr);
    return po;
}

} // namespace

void registerApiRoutes(HttpServer &server, const ServerContext &ctx)
{
    // 1. Health & Auth
    server.get(QStringLiteral("/api/health"), [ctx](const HttpRequest &) {
        QJsonObject obj;
        obj.insert(QStringLiteral("ok"), true);
        obj.insert(QStringLiteral("product"), AppInfo::productName());
        obj.insert(QStringLiteral("version"), AppInfo::version());
        obj.insert(QStringLiteral("hostName"), QSysInfo::machineHostName());
        obj.insert(QStringLiteral("startTime"), ctx.startTimeIso);
        obj.insert(QStringLiteral("uptimeMs"), QDateTime::currentMSecsSinceEpoch() - ctx.startEpochMs);
        obj.insert(QStringLiteral("authRequired"), !ctx.sessionToken.isEmpty());
        return HttpResponse::json(200, toCompactJson(obj));
    });

    server.post(QStringLiteral("/api/auth/session"), [ctx](const HttpRequest &req) {
        QJsonObject body;
        QString err;
        if (!parseJsonBody(req, &body, &err))
            return HttpResponse::error(400, err);
        const QString tok = body.value(QStringLiteral("token")).toString();
        if (!ctx.sessionToken.isEmpty() && tok != ctx.sessionToken)
            return HttpResponse::error(401, QStringLiteral("Token 校验失败"));
        QJsonObject resObj;
        resObj.insert(QStringLiteral("ok"), true);
        HttpResponse res = HttpResponse::json(200, toCompactJson(resObj));
        if (!ctx.sessionToken.isEmpty()) {
            res.extraHeaders.append(
                {QStringLiteral("Set-Cookie"),
                 QStringLiteral("tw_session=%1; Path=/; HttpOnly; SameSite=Strict").arg(ctx.sessionToken)});
        }
        return res;
    });

    // 2. Sysinfo & SSE Metrics Stream
    server.get(QStringLiteral("/api/sysinfo"), [ctx](const HttpRequest &) {
        return HttpResponse::json(200, toCompactJson(buildSysinfoSnapshot(ctx)));
    });

    server.sse(QStringLiteral("/api/stream/metrics"),
               [ctx](const HttpRequest &,
                     const std::function<bool(const QByteArray &)> &sendEvent,
                     const std::atomic<bool> &running) {
                   while (running.load()) {
                       const QByteArray payload = "event: metrics\ndata: "
                           + toCompactJson(buildSysinfoSnapshot(ctx)) + "\n\n";
                       if (!sendEvent(payload))
                           break;
                       for (int i = 0; i < 15 && running.load(); ++i)
                           std::this_thread::sleep_for(std::chrono::milliseconds(100));
                   }
               });

    // 3. Host File Browser & Text Reader
    server.get(QStringLiteral("/api/fs/list"), [](const HttpRequest &req) {
        QString path = req.queryParam(QStringLiteral("path")).trimmed();
        if (path.isEmpty())
            path = QDir::homePath();
        const QFileInfo dirInfo(path);
        if (!dirInfo.exists() || !dirInfo.isDir())
            return HttpResponse::error(404, QStringLiteral("目录不存在: %1").arg(path));

        const QDir dir(dirInfo.canonicalFilePath().isEmpty() ? dirInfo.absoluteFilePath()
                                                             : dirInfo.canonicalFilePath());
        QJsonArray entries;
        const QFileInfoList list = dir.entryInfoList(
            QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot,
            QDir::DirsFirst | QDir::Name | QDir::IgnoreCase);
        int count = 0;
        for (const QFileInfo &fi : list) {
            if (++count > 500) break;
            QJsonObject item;
            item.insert(QStringLiteral("name"), fi.fileName());
            item.insert(QStringLiteral("path"), fi.absoluteFilePath());
            item.insert(QStringLiteral("isDir"), fi.isDir());
            item.insert(QStringLiteral("isSymlink"), fi.isSymLink());
            item.insert(QStringLiteral("size"), fi.size());
            item.insert(QStringLiteral("mtime"), fi.lastModified().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")));
            entries.append(item);
        }

        QDir parentDir = dir;
        const QString parentPath = parentDir.cdUp() ? parentDir.absolutePath() : QString();
        QJsonObject obj;
        obj.insert(QStringLiteral("ok"), true);
        obj.insert(QStringLiteral("path"), dir.absolutePath());
        obj.insert(QStringLiteral("parent"), parentPath);
        obj.insert(QStringLiteral("entries"), entries);
        return HttpResponse::json(200, toCompactJson(obj));
    });

    server.post(QStringLiteral("/api/fs/read"), [](const HttpRequest &req) {
        QJsonObject body;
        QString err;
        if (!parseJsonBody(req, &body, &err))
            return HttpResponse::error(400, err);
        const QString path = body.value(QStringLiteral("path")).toString().trimmed();
        const QFileInfo fi(path);
        if (!fi.exists() || !fi.isFile())
            return HttpResponse::error(404, QStringLiteral("文件不存在: %1").arg(path));
        if (fi.size() > 2 * 1024 * 1024)
            return HttpResponse::error(413, QStringLiteral("文件超过 2 MiB 预览上限"));

        QString content;
        tw::cmp::TextEncoding detected = tw::cmp::TextEncoding::Utf8;
        if (!tw::cmp::loadTextFile(path, &content, &err, tw::cmp::TextEncoding::Auto, &detected))
            return HttpResponse::error(500, err);

        QJsonObject obj;
        obj.insert(QStringLiteral("ok"), true);
        obj.insert(QStringLiteral("path"), fi.absoluteFilePath());
        obj.insert(QStringLiteral("encoding"), tw::cmp::encodingDisplayName(detected));
        obj.insert(QStringLiteral("size"), fi.size());
        obj.insert(QStringLiteral("content"), content);
        return HttpResponse::json(200, toCompactJson(obj));
    });

    // 4. Compare (Real tw::cmp::* engines: Text / INI / 3-Way Merge / Folder)
    server.post(QStringLiteral("/api/compare/text"), [](const HttpRequest &req) {
        QJsonObject body;
        QString err;
        if (!parseJsonBody(req, &body, &err))
            return HttpResponse::error(400, err);

        tw::cmp::TextDiffOptions opt;
        opt.ignoreWhitespace = body.value(QStringLiteral("ignoreWhitespace")).toBool(false);
        opt.ignoreCase = body.value(QStringLiteral("ignoreCase")).toBool(false);
        opt.ignoreBlankLines = body.value(QStringLiteral("ignoreBlankLines")).toBool(false);

        const QStringList leftLines = tw::cmp::splitLines(body.value(QStringLiteral("left")).toString());
        const QStringList rightLines = tw::cmp::splitLines(body.value(QStringLiteral("right")).toString());
        const tw::cmp::TextDiffResult diff = tw::cmp::diffLines(leftLines, rightLines, opt);

        QJsonArray rowsArr;
        for (const auto &r : diff.rows) {
            QJsonObject ro;
            ro.insert(QStringLiteral("leftLineNo"), r.leftLineNo);
            ro.insert(QStringLiteral("rightLineNo"), r.rightLineNo);
            ro.insert(QStringLiteral("leftText"), r.leftText);
            ro.insert(QStringLiteral("rightText"), r.rightText);
            ro.insert(QStringLiteral("hunkIndex"), r.hunkIndex);
            QString kindStr = QStringLiteral("equal");
            if (r.kind == tw::cmp::DiffRowKind::Changed) kindStr = QStringLiteral("changed");
            else if (r.kind == tw::cmp::DiffRowKind::LeftOnly) kindStr = QStringLiteral("left");
            else if (r.kind == tw::cmp::DiffRowKind::RightOnly) kindStr = QStringLiteral("right");
            ro.insert(QStringLiteral("kind"), kindStr);

            if (!r.leftSpans.isEmpty()) {
                QJsonArray ls;
                for (const auto &sp : r.leftSpans) {
                    QJsonObject so;
                    so.insert(QStringLiteral("start"), sp.start);
                    so.insert(QStringLiteral("length"), sp.length);
                    ls.append(so);
                }
                ro.insert(QStringLiteral("leftSpans"), ls);
            }
            if (!r.rightSpans.isEmpty()) {
                QJsonArray rs;
                for (const auto &sp : r.rightSpans) {
                    QJsonObject so;
                    so.insert(QStringLiteral("start"), sp.start);
                    so.insert(QStringLiteral("length"), sp.length);
                    rs.append(so);
                }
                ro.insert(QStringLiteral("rightSpans"), rs);
            }
            rowsArr.append(ro);
        }

        const int total = diff.equalCount + diff.changedCount + diff.leftOnlyCount + diff.rightOnlyCount;
        const double similarity = total > 0
            ? (100.0 * static_cast<double>(diff.equalCount) / static_cast<double>(total))
            : 100.0;

        QJsonObject obj;
        obj.insert(QStringLiteral("ok"), true);
        obj.insert(QStringLiteral("equalCount"), diff.equalCount);
        obj.insert(QStringLiteral("changedCount"), diff.changedCount);
        obj.insert(QStringLiteral("leftOnlyCount"), diff.leftOnlyCount);
        obj.insert(QStringLiteral("rightOnlyCount"), diff.rightOnlyCount);
        obj.insert(QStringLiteral("hunkCount"), diff.hunks.size());
        obj.insert(QStringLiteral("similarity"), qRound(similarity * 10.0) / 10.0);
        obj.insert(QStringLiteral("rows"), rowsArr);
        return HttpResponse::json(200, toCompactJson(obj));
    });

    server.post(QStringLiteral("/api/compare/ini"), [](const HttpRequest &req) {
        QJsonObject body;
        QString err;
        if (!parseJsonBody(req, &body, &err))
            return HttpResponse::error(400, err);
        const bool ignoreCase = body.value(QStringLiteral("ignoreCase")).toBool(false);
        const auto leftDoc = tw::cmp::parseIni(body.value(QStringLiteral("left")).toString());
        const auto rightDoc = tw::cmp::parseIni(body.value(QStringLiteral("right")).toString());
        const auto diff = tw::cmp::diffIni(leftDoc, rightDoc, ignoreCase);

        QJsonArray arr;
        for (const auto &e : diff.entries) {
            QJsonObject eo;
            eo.insert(QStringLiteral("section"), e.section);
            eo.insert(QStringLiteral("key"), e.key);
            eo.insert(QStringLiteral("leftValue"), e.leftValue);
            eo.insert(QStringLiteral("rightValue"), e.rightValue);
            QString k = QStringLiteral("equal");
            if (e.kind == tw::cmp::IniDiffKind::Changed) k = QStringLiteral("changed");
            else if (e.kind == tw::cmp::IniDiffKind::LeftOnly) k = QStringLiteral("left");
            else if (e.kind == tw::cmp::IniDiffKind::RightOnly) k = QStringLiteral("right");
            eo.insert(QStringLiteral("kind"), k);
            arr.append(eo);
        }

        QJsonObject obj;
        obj.insert(QStringLiteral("ok"), true);
        obj.insert(QStringLiteral("equalCount"), diff.equalCount);
        obj.insert(QStringLiteral("changedCount"), diff.changedCount);
        obj.insert(QStringLiteral("leftOnlyCount"), diff.leftOnlyCount);
        obj.insert(QStringLiteral("rightOnlyCount"), diff.rightOnlyCount);
        obj.insert(QStringLiteral("entries"), arr);
        return HttpResponse::json(200, toCompactJson(obj));
    });

    server.post(QStringLiteral("/api/compare/merge"), [](const HttpRequest &req) {
        QJsonObject body;
        QString err;
        if (!parseJsonBody(req, &body, &err))
            return HttpResponse::error(400, err);
        const auto res = tw::cmp::mergeThreeWay(
            tw::cmp::splitLines(body.value(QStringLiteral("base")).toString()),
            tw::cmp::splitLines(body.value(QStringLiteral("left")).toString()),
            tw::cmp::splitLines(body.value(QStringLiteral("right")).toString()));

        QJsonArray chunks;
        for (const auto &c : res.chunks) {
            QJsonObject co;
            co.insert(QStringLiteral("index"), c.index);
            QString kind = QStringLiteral("equal");
            if (c.kind == tw::cmp::MergeChunkKind::LeftChanged) kind = QStringLiteral("left");
            else if (c.kind == tw::cmp::MergeChunkKind::RightChanged) kind = QStringLiteral("right");
            else if (c.kind == tw::cmp::MergeChunkKind::BothSame) kind = QStringLiteral("both");
            else if (c.kind == tw::cmp::MergeChunkKind::Conflict) kind = QStringLiteral("conflict");
            co.insert(QStringLiteral("kind"), kind);
            co.insert(QStringLiteral("baseText"), c.baseLines.join(QLatin1Char('\n')));
            co.insert(QStringLiteral("leftText"), c.leftLines.join(QLatin1Char('\n')));
            co.insert(QStringLiteral("rightText"), c.rightLines.join(QLatin1Char('\n')));
            co.insert(QStringLiteral("resolvedText"), c.resolvedLines().join(QLatin1Char('\n')));
            chunks.append(co);
        }

        QJsonObject obj;
        obj.insert(QStringLiteral("ok"), true);
        obj.insert(QStringLiteral("conflictCount"), res.conflictCount);
        obj.insert(QStringLiteral("autoMergedCount"), res.autoMergedCount);
        obj.insert(QStringLiteral("mergedText"), res.buildMergedText());
        obj.insert(QStringLiteral("chunks"), chunks);
        return HttpResponse::json(200, toCompactJson(obj));
    });

    server.post(QStringLiteral("/api/compare/folder"), [](const HttpRequest &req) {
        QJsonObject body;
        QString err;
        if (!parseJsonBody(req, &body, &err))
            return HttpResponse::error(400, err);
        const QString leftDir = body.value(QStringLiteral("leftDir")).toString().trimmed();
        const QString rightDir = body.value(QStringLiteral("rightDir")).toString().trimmed();
        if (!QFileInfo(leftDir).isDir() || !QFileInfo(rightDir).isDir())
            return HttpResponse::error(400, QStringLiteral("左右两侧必须是存在的目录路径"));

        tw::cmp::FolderCompareOptions opt;
        const QString mode = body.value(QStringLiteral("mode")).toString(QStringLiteral("md5"));
        if (mode == QLatin1String("size")) opt.mode = tw::cmp::FolderCompareMode::SizeAndTime;
        else if (mode == QLatin1String("sha256")) opt.mode = tw::cmp::FolderCompareMode::ContentSha256;
        else opt.mode = tw::cmp::FolderCompareMode::ContentMd5;

        const auto res = tw::cmp::compareFolders(leftDir, rightDir, opt);
        QJsonArray arr;
        for (const auto &e : res.entries) {
            QJsonObject eo;
            eo.insert(QStringLiteral("relPath"), e.relPath);
            eo.insert(QStringLiteral("isDir"), e.isDir);
            eo.insert(QStringLiteral("leftSize"), e.leftSize);
            eo.insert(QStringLiteral("rightSize"), e.rightSize);
            eo.insert(QStringLiteral("leftMd5"), e.leftMd5);
            eo.insert(QStringLiteral("rightMd5"), e.rightMd5);
            QString st = QStringLiteral("same");
            if (e.status == tw::cmp::FolderEntryStatus::Different) st = QStringLiteral("different");
            else if (e.status == tw::cmp::FolderEntryStatus::LeftNewer) st = QStringLiteral("left_newer");
            else if (e.status == tw::cmp::FolderEntryStatus::RightNewer) st = QStringLiteral("right_newer");
            else if (e.status == tw::cmp::FolderEntryStatus::LeftOnly) st = QStringLiteral("left_only");
            else if (e.status == tw::cmp::FolderEntryStatus::RightOnly) st = QStringLiteral("right_only");
            eo.insert(QStringLiteral("status"), st);
            arr.append(eo);
        }

        QJsonObject obj;
        obj.insert(QStringLiteral("ok"), true);
        obj.insert(QStringLiteral("sameCount"), res.sameCount);
        obj.insert(QStringLiteral("diffCount"), res.diffCount);
        obj.insert(QStringLiteral("leftOnlyCount"), res.leftOnlyCount);
        obj.insert(QStringLiteral("rightOnlyCount"), res.rightOnlyCount);
        obj.insert(QStringLiteral("elapsedMs"), res.elapsedMs);
        obj.insert(QStringLiteral("entries"), arr);
        return HttpResponse::json(200, toCompactJson(obj));
    });

    // 4.5 Remote SSH Compare (Test / List / Read / Mixed Local-Remote & Remote-Remote Folder Compare)
    auto parseRemoteObj = [](const QJsonObject &o) {
        tw::cmp::RemoteTarget t;
        t.host = o.value(QStringLiteral("host")).toString().trimmed();
        t.port = o.value(QStringLiteral("port")).toInt(22);
        t.user = o.value(QStringLiteral("user")).toString().trimmed();
        t.password = o.value(QStringLiteral("password")).toString();
        t.keyPath = o.value(QStringLiteral("keyPath")).toString().trimmed();
        t.remotePath = o.value(QStringLiteral("remotePath")).toString().trimmed();
        return t;
    };

    server.post(QStringLiteral("/api/remote/test"), [parseRemoteObj](const HttpRequest &req) {
        QJsonObject body;
        QString err;
        if (!parseJsonBody(req, &body, &err))
            return HttpResponse::error(400, err);
        const auto target = parseRemoteObj(body);
        QString msg;
        const bool ok = tw::cmp::testRemoteConnection(target, &msg);
        if (!ok)
            return HttpResponse::error(400, msg);
        QJsonObject obj;
        obj.insert(QStringLiteral("ok"), true);
        obj.insert(QStringLiteral("message"), msg);
        return HttpResponse::json(200, toCompactJson(obj));
    });

    server.post(QStringLiteral("/api/remote/list"), [parseRemoteObj](const HttpRequest &req) {
        QJsonObject body;
        QString err;
        if (!parseJsonBody(req, &body, &err))
            return HttpResponse::error(400, err);
        const auto target = parseRemoteObj(body);
        QString curPath;
        QString parPath;
        QVector<tw::cmp::RemoteFsEntry> list;
        if (!tw::cmp::listRemoteDirectory(target, &curPath, &parPath, &list, &err))
            return HttpResponse::error(400, err);

        QJsonArray entries;
        for (const auto &e : list) {
            QJsonObject eo;
            eo.insert(QStringLiteral("name"), e.name);
            eo.insert(QStringLiteral("path"), e.path);
            eo.insert(QStringLiteral("isDir"), e.isDir);
            eo.insert(QStringLiteral("isSymlink"), e.isSymlink);
            eo.insert(QStringLiteral("size"), e.size);
            eo.insert(QStringLiteral("mtime"), e.mtime);
            entries.append(eo);
        }
        QJsonObject obj;
        obj.insert(QStringLiteral("ok"), true);
        obj.insert(QStringLiteral("path"), curPath);
        obj.insert(QStringLiteral("parent"), parPath);
        obj.insert(QStringLiteral("entries"), entries);
        return HttpResponse::json(200, toCompactJson(obj));
    });

    server.post(QStringLiteral("/api/remote/read"), [parseRemoteObj](const HttpRequest &req) {
        QJsonObject body;
        QString err;
        if (!parseJsonBody(req, &body, &err))
            return HttpResponse::error(400, err);
        const auto target = parseRemoteObj(body);
        QString content;
        tw::cmp::TextEncoding enc = tw::cmp::TextEncoding::Utf8;
        if (!tw::cmp::readRemoteTextFile(target, &content, &enc, &err))
            return HttpResponse::error(400, err);
        QJsonObject obj;
        obj.insert(QStringLiteral("ok"), true);
        obj.insert(QStringLiteral("label"), target.displayLabel());
        obj.insert(QStringLiteral("encoding"), tw::cmp::encodingDisplayName(enc));
        obj.insert(QStringLiteral("content"), content);
        return HttpResponse::json(200, toCompactJson(obj));
    });

    server.post(QStringLiteral("/api/remote/compare-folder"), [parseRemoteObj](const HttpRequest &req) {
        QJsonObject body;
        QString err;
        if (!parseJsonBody(req, &body, &err))
            return HttpResponse::error(400, err);

        const bool leftIsRemote = body.value(QStringLiteral("leftIsRemote")).toBool(false);
        const bool rightIsRemote = body.value(QStringLiteral("rightIsRemote")).toBool(false);
        const QString leftLocalDir = body.value(QStringLiteral("leftLocalDir")).toString().trimmed();
        const QString rightLocalDir = body.value(QStringLiteral("rightLocalDir")).toString().trimmed();
        const auto leftRemote = parseRemoteObj(body.value(QStringLiteral("leftRemote")).toObject());
        const auto rightRemote = parseRemoteObj(body.value(QStringLiteral("rightRemote")).toObject());

        tw::cmp::FolderCompareOptions opt;
        const QString mode = body.value(QStringLiteral("mode")).toString(QStringLiteral("md5"));
        if (mode == QLatin1String("size")) opt.mode = tw::cmp::FolderCompareMode::SizeAndTime;
        else if (mode == QLatin1String("sha256")) opt.mode = tw::cmp::FolderCompareMode::ContentSha256;
        else opt.mode = tw::cmp::FolderCompareMode::ContentMd5;

        const auto res = tw::cmp::compareFoldersMixed(
            leftIsRemote, leftLocalDir, leftRemote,
            rightIsRemote, rightLocalDir, rightRemote,
            opt, {}, &err);
        if (!err.isEmpty())
            return HttpResponse::error(400, err);

        QJsonArray arr;
        for (const auto &e : res.entries) {
            QJsonObject eo;
            eo.insert(QStringLiteral("relPath"), e.relPath);
            eo.insert(QStringLiteral("isDir"), e.isDir);
            eo.insert(QStringLiteral("leftExists"), e.leftExists);
            eo.insert(QStringLiteral("rightExists"), e.rightExists);
            eo.insert(QStringLiteral("leftSize"), e.leftSize);
            eo.insert(QStringLiteral("rightSize"), e.rightSize);
            eo.insert(QStringLiteral("leftMd5"), e.leftMd5);
            eo.insert(QStringLiteral("rightMd5"), e.rightMd5);
            QString st = QStringLiteral("same");
            if (e.status == tw::cmp::FolderEntryStatus::Different) st = QStringLiteral("different");
            else if (e.status == tw::cmp::FolderEntryStatus::LeftNewer) st = QStringLiteral("left_newer");
            else if (e.status == tw::cmp::FolderEntryStatus::RightNewer) st = QStringLiteral("right_newer");
            else if (e.status == tw::cmp::FolderEntryStatus::LeftOnly) st = QStringLiteral("left_only");
            else if (e.status == tw::cmp::FolderEntryStatus::RightOnly) st = QStringLiteral("right_only");
            eo.insert(QStringLiteral("status"), st);
            arr.append(eo);
        }

        QJsonObject obj;
        obj.insert(QStringLiteral("ok"), true);
        obj.insert(QStringLiteral("sameCount"), res.sameCount);
        obj.insert(QStringLiteral("diffCount"), res.diffCount);
        obj.insert(QStringLiteral("leftOnlyCount"), res.leftOnlyCount);
        obj.insert(QStringLiteral("rightOnlyCount"), res.rightOnlyCount);
        obj.insert(QStringLiteral("elapsedMs"), res.elapsedMs);
        obj.insert(QStringLiteral("entries"), arr);
        return HttpResponse::json(200, toCompactJson(obj));
    });

    // 5. Deploy (Real tw::dep::* engines, shared <root>/tools/deploy/ with Qt Desktop)
    server.get(QStringLiteral("/api/deploy/plans"), [ctx](const HttpRequest &) {
        const auto plans = tw::dep::loadDeployPlans(deployDataDirPath(ctx));
        QJsonArray arr;
        for (const auto &p : plans)
            arr.append(planToSummaryJson(p));
        QJsonObject obj;
        obj.insert(QStringLiteral("ok"), true);
        obj.insert(QStringLiteral("plans"), arr);
        return HttpResponse::json(200, toCompactJson(obj));
    });

    server.post(QStringLiteral("/api/deploy/sample"), [ctx](const HttpRequest &) {
        const QString depDir = deployDataDirPath(ctx);
        tw::dep::DeployPlan sample;
        QString err;
        if (!tw::dep::createSampleDeployPlan(depDir, &sample, &err))
            return HttpResponse::error(500, err);
        auto plans = tw::dep::loadDeployPlans(depDir);
        plans.prepend(sample);
        if (!tw::dep::saveDeployPlans(depDir, plans, &err))
            return HttpResponse::error(500, err);
        QJsonObject obj;
        obj.insert(QStringLiteral("ok"), true);
        obj.insert(QStringLiteral("plan"), planToSummaryJson(sample));
        return HttpResponse::json(200, toCompactJson(obj));
    });

    server.post(QStringLiteral("/api/deploy/preflight"), [ctx](const HttpRequest &req) {
        QJsonObject body;
        QString err;
        if (!parseJsonBody(req, &body, &err))
            return HttpResponse::error(400, err);
        const QString planId = body.value(QStringLiteral("planId")).toString();
        const auto plans = tw::dep::loadDeployPlans(deployDataDirPath(ctx));
        for (const auto &p : plans) {
            if (p.id == planId) {
                const QStringList warnings = tw::dep::preflightCheck(p);
                QJsonObject obj;
                obj.insert(QStringLiteral("ok"), true);
                obj.insert(QStringLiteral("passed"), warnings.isEmpty());
                obj.insert(QStringLiteral("warnings"), QJsonArray::fromStringList(warnings));
                return HttpResponse::json(200, toCompactJson(obj));
            }
        }
        return HttpResponse::error(404, QStringLiteral("未找到指定部署方案"));
    });

    server.post(QStringLiteral("/api/deploy/execute"), [ctx](const HttpRequest &req) {
        QJsonObject body;
        QString err;
        if (!parseJsonBody(req, &body, &err))
            return HttpResponse::error(400, err);
        const QString planId = body.value(QStringLiteral("planId")).toString();
        const QString depDir = deployDataDirPath(ctx);
        const auto plans = tw::dep::loadDeployPlans(depDir);
        for (const auto &p : plans) {
            if (p.id == planId) {
                const auto flat = tw::dep::flattenPlanSteps(p);
                const QString backupRoot = QDir(depDir).filePath(
                    QStringLiteral("deploy/backups/%1").arg(
                        QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss"))));
                QDir().mkpath(backupRoot);

                QJsonArray records;
                QString lastExtractDir;
                bool allOk = true;
                for (const auto &fs : flat) {
                    const auto rec = tw::dep::executeStep(
                        fs.step, fs.flatIndex, lastExtractDir, backupRoot,
                        {}, {}, fs.hierarchyNo, fs.groupPath, fs.topGroupName,
                        fs.effectiveEnabled, p.variables, p.dbProfiles);
                    if (fs.step.type == tw::dep::StepType::ExtractArchive
                        && rec.state == tw::dep::StepRunState::Success) {
                        lastExtractDir = tw::dep::resolveStepPath(fs.step.targetPath, lastExtractDir, p.variables);
                    }
                    if (rec.state == tw::dep::StepRunState::Failed)
                        allOk = false;

                    QJsonObject ro;
                    ro.insert(QStringLiteral("hierarchyNo"), rec.hierarchyNo);
                    ro.insert(QStringLiteral("stepName"), rec.stepName);
                    ro.insert(QStringLiteral("state"), tw::dep::stepRunStateName(rec.state));
                    ro.insert(QStringLiteral("elapsedMs"), rec.elapsedMs);
                    ro.insert(QStringLiteral("filesProcessed"), rec.filesProcessed);
                    ro.insert(QStringLiteral("summary"), rec.summary);
                    ro.insert(QStringLiteral("error"), rec.errorMessage);
                    ro.insert(QStringLiteral("logs"), QJsonArray::fromStringList(rec.logs));
                    records.append(ro);
                    if (!allOk && fs.step.errorPolicy == tw::dep::StepErrorPolicy::StopOnError)
                        break;
                }

                QJsonObject obj;
                obj.insert(QStringLiteral("ok"), allOk);
                obj.insert(QStringLiteral("records"), records);
                return HttpResponse::json(200, toCompactJson(obj));
            }
        }
        return HttpResponse::error(404, QStringLiteral("未找到指定部署方案"));
    });

    server.post(QStringLiteral("/api/deploy/verify"), [ctx](const HttpRequest &req) {
        QJsonObject body;
        QString err;
        if (!parseJsonBody(req, &body, &err))
            return HttpResponse::error(400, err);
        const QString planId = body.value(QStringLiteral("planId")).toString();
        const auto plans = tw::dep::loadDeployPlans(deployDataDirPath(ctx));
        for (const auto &p : plans) {
            if (p.id == planId) {
                const auto vr = tw::dep::verifyFullPlan(p);
                QJsonArray items;
                for (const auto &it : vr.items) {
                    QJsonObject io;
                    io.insert(QStringLiteral("targetPath"), it.targetPath);
                    io.insert(QStringLiteral("sourceHierarchyNo"), it.sourceHierarchyNo);
                    io.insert(QStringLiteral("sourceStepName"), it.sourceStepName);
                    io.insert(QStringLiteral("status"), tw::dep::verifyStatusName(it.status));
                    io.insert(QStringLiteral("detail"), it.detail);
                    items.append(io);
                }
                QJsonObject obj;
                obj.insert(QStringLiteral("ok"), true);
                obj.insert(QStringLiteral("passCount"), vr.passCount);
                obj.insert(QStringLiteral("mismatchCount"), vr.mismatchCount);
                obj.insert(QStringLiteral("missingCount"), vr.missingCount);
                obj.insert(QStringLiteral("overriddenCount"), vr.overriddenCount);
                obj.insert(QStringLiteral("errorCount"), vr.errorCount);
                obj.insert(QStringLiteral("elapsedMs"), vr.elapsedMs);
                obj.insert(QStringLiteral("items"), items);
                obj.insert(QStringLiteral("report"), tw::dep::formatVerifyReport(p, vr));
                return HttpResponse::json(200, toCompactJson(obj));
            }
        }
        return HttpResponse::error(404, QStringLiteral("未找到指定部署方案"));
    });

    // 6. Custom Scripts (Real 0600 CRUD + Real QProcess setpgid execution)
    server.get(QStringLiteral("/api/scripts"), [ctx](const HttpRequest &) {
        std::lock_guard<std::mutex> lock(scriptsMutex());
        QJsonObject obj;
        obj.insert(QStringLiteral("ok"), true);
        obj.insert(QStringLiteral("scripts"), loadScriptsArray(ctx));
        return HttpResponse::json(200, toCompactJson(obj));
    });

    server.get(QStringLiteral("/api/scripts/history"), [ctx](const HttpRequest &) {
        std::lock_guard<std::mutex> lock(scriptsMutex());
        QJsonObject obj;
        obj.insert(QStringLiteral("ok"), true);
        obj.insert(QStringLiteral("history"), loadScriptHistory(ctx));
        return HttpResponse::json(200, toCompactJson(obj));
    });

    server.post(QStringLiteral("/api/scripts"), [ctx](const HttpRequest &req) {
        QJsonObject body;
        QString err;
        if (!parseJsonBody(req, &body, &err))
            return HttpResponse::error(400, err);
        QString id = body.value(QStringLiteral("id")).toString().trimmed();
        if (id.isEmpty())
            id = QStringLiteral("script-%1").arg(QUuid::createUuid().toString(QUuid::Id128).left(8));
        static const QRegularExpression validIdRe(QStringLiteral("^[A-Za-z0-9_-]{1,64}$"));
        if (!validIdRe.match(id).hasMatch())
            return HttpResponse::error(400, QStringLiteral("非法脚本 ID"));

        body.insert(QStringLiteral("id"), id);
        body.insert(QStringLiteral("updatedAt"), QDateTime::currentDateTime().toString(Qt::ISODate));

        std::lock_guard<std::mutex> lock(scriptsMutex());
        QJsonArray arr = loadScriptsArray(ctx);
        bool replaced = false;
        for (int i = 0; i < arr.size(); ++i) {
            if (arr.at(i).toObject().value(QStringLiteral("id")).toString() == id) {
                arr.replace(i, body);
                replaced = true;
                break;
            }
        }
        if (!replaced)
            arr.prepend(body);
        if (!saveScriptsArray(ctx, arr, &err))
            return HttpResponse::error(500, err);

        QJsonObject obj;
        obj.insert(QStringLiteral("ok"), true);
        obj.insert(QStringLiteral("script"), body);
        return HttpResponse::json(200, toCompactJson(obj));
    });

    server.delPrefix(QStringLiteral("/api/scripts/"), [ctx](const HttpRequest &req) {
        const QString id = req.path.mid(QStringLiteral("/api/scripts/").size()).trimmed();
        std::lock_guard<std::mutex> lock(scriptsMutex());
        QJsonArray arr = loadScriptsArray(ctx);
        QJsonArray next;
        bool found = false;
        for (const QJsonValue &v : arr) {
            if (v.toObject().value(QStringLiteral("id")).toString() == id) {
                found = true;
                continue;
            }
            next.append(v);
        }
        if (!found)
            return HttpResponse::error(404, QStringLiteral("脚本不存在: %1").arg(id));
        QString err;
        if (!saveScriptsArray(ctx, next, &err))
            return HttpResponse::error(500, err);
        QJsonObject obj;
        obj.insert(QStringLiteral("ok"), true);
        return HttpResponse::json(200, toCompactJson(obj));
    });

    server.post(QStringLiteral("/api/scripts/run"), [ctx](const HttpRequest &req) {
        QJsonObject body;
        QString err;
        if (!parseJsonBody(req, &body, &err))
            return HttpResponse::error(400, err);

        const QString runner = body.value(QStringLiteral("runner")).toString(QStringLiteral("bash")).toLower();
        const QString code = body.value(QStringLiteral("inlineCode")).toString();
        const QString name = body.value(QStringLiteral("name")).toString(QStringLiteral("临时脚本"));
        const QString workDir = body.value(QStringLiteral("workDir")).toString().trimmed();
        const int timeoutSec = qBound(1, body.value(QStringLiteral("timeoutSec")).toInt(30), 300);

        QString program;
        QStringList args;
        if (runner == QLatin1String("python3") || runner == QLatin1String("python")) {
            program = QStringLiteral("python3");
            args << QStringLiteral("-c") << code;
        } else if (runner == QLatin1String("sh")) {
            program = QStringLiteral("/bin/sh");
            args << QStringLiteral("-c") << code;
        } else {
            program = QStringLiteral("/bin/bash");
            args << QStringLiteral("-c") << code;
        }

        class PgProcess : public QProcess
        {
        protected:
            void setupChildProcess() override
            {
                ::setpgid(0, 0);
            }
        };

        PgProcess proc;
        proc.setProcessEnvironment(cleanHostProcessEnvironment());
        if (!workDir.isEmpty() && QFileInfo(workDir).isDir())
            proc.setWorkingDirectory(workDir);

        QElapsedTimer timer;
        timer.start();
        proc.start(program, args);
        if (!proc.waitForStarted(5000))
            return HttpResponse::error(500, QStringLiteral("启动解释器失败: %1").arg(proc.errorString()));

        const bool finished = proc.waitForFinished(timeoutSec * 1000);
        bool timedOut = false;
        if (!finished) {
            timedOut = true;
            const qint64 pid = proc.processId();
            if (pid > 0) {
                ::kill(-static_cast<pid_t>(pid), SIGTERM);
                if (!proc.waitForFinished(1500)) {
                    ::kill(-static_cast<pid_t>(pid), SIGKILL);
                    proc.waitForFinished(1000);
                }
            }
        }

        const qint64 elapsedMs = timer.elapsed();
        const QString stdoutText = QString::fromUtf8(proc.readAllStandardOutput()).left(256 * 1024);
        const QString stderrText = QString::fromUtf8(proc.readAllStandardError()).left(256 * 1024);
        const int exitCode = timedOut ? -1 : proc.exitCode();

        QJsonObject hist;
        hist.insert(QStringLiteral("timestamp"), QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")));
        hist.insert(QStringLiteral("name"), name);
        hist.insert(QStringLiteral("runner"), runner);
        hist.insert(QStringLiteral("exitCode"), exitCode);
        hist.insert(QStringLiteral("timedOut"), timedOut);
        hist.insert(QStringLiteral("elapsedMs"), elapsedMs);
        {
            std::lock_guard<std::mutex> lock(scriptsMutex());
            appendScriptHistory(ctx, hist);
        }

        QJsonObject obj;
        obj.insert(QStringLiteral("ok"), !timedOut && exitCode == 0);
        obj.insert(QStringLiteral("exitCode"), exitCode);
        obj.insert(QStringLiteral("timedOut"), timedOut);
        obj.insert(QStringLiteral("elapsedMs"), elapsedMs);
        obj.insert(QStringLiteral("stdout"), stdoutText);
        obj.insert(QStringLiteral("stderr"), stderrText);
        return HttpResponse::json(200, toCompactJson(obj));
    });

    // 7. Core Analyze (Real tw::CoreTriage::run)
    server.post(QStringLiteral("/api/core-analyze"), [](const HttpRequest &req) {
        QJsonObject body;
        QString err;
        if (!parseJsonBody(req, &body, &err))
            return HttpResponse::error(400, err);

        tw::TriageInput input;
        input.corePath = body.value(QStringLiteral("corePath")).toString().trimmed();
        input.programPath = body.value(QStringLiteral("programPath")).toString().trimmed();
        input.debugPath = body.value(QStringLiteral("debugPath")).toString().trimmed();
        input.directory = body.value(QStringLiteral("directory")).toString().trimmed();

        tw::SystemArgvHost host;
        const tw::TriageOutcome out = tw::CoreTriage::run(input, host);

        QJsonArray steps;
        for (const auto &s : out.steps) {
            QJsonObject so;
            so.insert(QStringLiteral("heading"), s.heading);
            so.insert(QStringLiteral("purpose"), s.purpose);
            so.insert(QStringLiteral("commandLine"), s.commandLine);
            so.insert(QStringLiteral("situation"), s.situation);
            so.insert(QStringLiteral("excerpt"), s.excerpt);
            so.insert(QStringLiteral("meaning"), s.meaning);
            so.insert(QStringLiteral("invoked"), s.invoked);
            steps.append(so);
        }

        QJsonObject obj;
        obj.insert(QStringLiteral("ok"), out.accepted);
        obj.insert(QStringLiteral("coreFile"), out.coreFile);
        obj.insert(QStringLiteral("signalCode"), out.signalCode);
        obj.insert(QStringLiteral("signalToken"), out.signalToken);
        obj.insert(QStringLiteral("fault"), out.fault);
        obj.insert(QStringLiteral("place"), out.place);
        obj.insert(QStringLiteral("likely"), out.likely);
        obj.insert(QStringLiteral("advice"), out.advice);
        obj.insert(QStringLiteral("caveats"), QJsonArray::fromStringList(out.caveats));
        obj.insert(QStringLiteral("document"), out.document);
        obj.insert(QStringLiteral("steps"), steps);
        return HttpResponse::json(200, toCompactJson(obj));
    });

    // 8. Filter & Unique (Real tw::walkTree + tw::distillTerms + tw::removeListed)
    server.post(QStringLiteral("/api/filter-unique/scan"), [](const HttpRequest &req) {
        QJsonObject body;
        QString err;
        if (!parseJsonBody(req, &body, &err))
            return HttpResponse::error(400, err);

        const QString rootPath = body.value(QStringLiteral("rootPath")).toString().trimmed();
        const QString termsText = body.value(QStringLiteral("terms")).toString();
        QString usable;
        const QString refusal = tw::rootRefusal(rootPath, &usable);
        if (!refusal.isEmpty())
            return HttpResponse::error(400, refusal);

        const QVector<tw::Term> terms = tw::distillTerms(termsText);
        std::atomic<bool> cancel{false};
        const tw::TreeWalk walk = tw::walkTree(usable, terms, cancel, 0, {});
        if (!walk.error.isEmpty())
            return HttpResponse::error(500, walk.error);

        QJsonArray filesArr;
        int matchedCount = 0;
        for (const auto &f : walk.files) {
            if (f.matched) ++matchedCount;
            if (filesArr.size() < 2000) {
                QJsonObject fo;
                fo.insert(QStringLiteral("absolutePath"), f.absolutePath);
                fo.insert(QStringLiteral("relativePath"), f.relativePath);
                fo.insert(QStringLiteral("fileName"), f.fileName);
                fo.insert(QStringLiteral("matched"), f.matched);
                fo.insert(QStringLiteral("hits"), QJsonArray::fromStringList(f.hits));
                filesArr.append(fo);
            }
        }
        QJsonArray issuesArr;
        for (const auto &is : walk.issues) {
            QJsonObject io;
            io.insert(QStringLiteral("path"), is.path);
            io.insert(QStringLiteral("reason"), is.reason);
            issuesArr.append(io);
        }

        QJsonObject obj;
        obj.insert(QStringLiteral("ok"), true);
        obj.insert(QStringLiteral("rootPath"), walk.rootPath);
        obj.insert(QStringLiteral("totalFiles"), walk.files.size());
        obj.insert(QStringLiteral("matchedCount"), matchedCount);
        obj.insert(QStringLiteral("termCount"), terms.size());
        obj.insert(QStringLiteral("files"), filesArr);
        obj.insert(QStringLiteral("issues"), issuesArr);
        return HttpResponse::json(200, toCompactJson(obj));
    });

    server.post(QStringLiteral("/api/filter-unique/remove"), [](const HttpRequest &req) {
        QJsonObject body;
        QString err;
        if (!parseJsonBody(req, &body, &err))
            return HttpResponse::error(400, err);
        const QString rootPath = body.value(QStringLiteral("rootPath")).toString().trimmed();
        const QJsonArray pathsJson = body.value(QStringLiteral("paths")).toArray();
        QStringList paths;
        for (const QJsonValue &v : pathsJson)
            paths.append(v.toString());

        std::atomic<bool> cancel{false};
        const tw::RemovalBatch batch = tw::removeListed(rootPath, paths, cancel, 0, {});
        if (!batch.error.isEmpty())
            return HttpResponse::error(400, batch.error);

        int removedCount = 0;
        QJsonArray items;
        for (const auto &it : batch.items) {
            if (it.removed) ++removedCount;
            QJsonObject io;
            io.insert(QStringLiteral("path"), it.absolutePath);
            io.insert(QStringLiteral("removed"), it.removed);
            io.insert(QStringLiteral("error"), it.error);
            items.append(io);
        }
        QJsonObject obj;
        obj.insert(QStringLiteral("ok"), true);
        obj.insert(QStringLiteral("removedCount"), removedCount);
        obj.insert(QStringLiteral("items"), items);
        return HttpResponse::json(200, toCompactJson(obj));
    });

    // 9. Param Check (Real tw::parseSheet + tw::composeSheet for JSON / XML / INI)
    server.post(QStringLiteral("/api/param-check/parse"), [](const HttpRequest &req) {
        QJsonObject body;
        QString err;
        if (!parseJsonBody(req, &body, &err))
            return HttpResponse::error(400, err);
        const QString text = body.value(QStringLiteral("content")).toString();
        const QString fmt = body.value(QStringLiteral("format")).toString(QStringLiteral("auto")).toLower();
        const QString suffix = body.value(QStringLiteral("suffix")).toString();

        tw::Notation reqNot = tw::Notation::Automatic;
        if (fmt == QLatin1String("json")) reqNot = tw::Notation::Json;
        else if (fmt == QLatin1String("xml")) reqNot = tw::Notation::Xml;
        else if (fmt == QLatin1String("ini")) reqNot = tw::Notation::Ini;

        const tw::Sheet sheet = tw::parseSheet(text, reqNot, suffix);
        QJsonObject obj;
        obj.insert(QStringLiteral("ok"), sheet.ok);
        obj.insert(QStringLiteral("notation"), tw::notationCaption(sheet.notation));
        obj.insert(QStringLiteral("message"), sheet.message);
        obj.insert(QStringLiteral("line"), sheet.line);
        obj.insert(QStringLiteral("column"), sheet.column);
        if (sheet.ok && sheet.root) {
            obj.insert(QStringLiteral("tree"), nodeToJson(sheet.root.get()));
            QString composeErr;
            const QString formatted = tw::composeSheet(sheet, &composeErr);
            if (composeErr.isEmpty())
                obj.insert(QStringLiteral("formatted"), formatted);
        }
        return HttpResponse::json(200, toCompactJson(obj));
    });
}

} // namespace web
} // namespace tw
