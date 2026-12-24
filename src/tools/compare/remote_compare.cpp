#include "tools/compare/remote_compare.h"

#include "core/process_env.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QTemporaryDir>

#include <csignal>
#include <sys/stat.h>
#include <unistd.h>

namespace tw {
namespace cmp {
namespace {

constexpr qint64 kMaxRemoteReadBytes = 4 * 1024 * 1024; // 4 MiB

QString shellQuote(const QString &s)
{
    QString out = s;
    out.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
    return QLatin1Char('\'') + out + QLatin1Char('\'');
}

bool hasForbiddenChars(const QString &s)
{
    for (const QChar c : s) {
        if (c.isSpace() || c.unicode() < 32 || c.unicode() == 127)
            return true;
    }
    return false;
}

struct SshExecResult
{
    bool ok = false;
    int exitCode = -1;
    QByteArray stdoutBytes;
    QString stderrText;
};

class SshSessionProcess : public QProcess
{
protected:
    void setupChildProcess() override
    {
        ::setsid();
    }
};

SshExecResult runSshCommand(const RemoteTarget &target,
                            const QString &remoteCmd,
                            int timeoutMs,
                            const std::function<bool()> &isCanceled = {})
{
    SshExecResult res;
    QString err;
    if (!target.isValid(&err)) {
        res.stderrText = err;
        return res;
    }

    QTemporaryDir askpassDir;
    QProcessEnvironment env = cleanHostProcessEnvironment();

    QStringList args;
    args << QStringLiteral("-p") << QString::number(target.port)
         << QStringLiteral("-o") << QStringLiteral("ConnectTimeout=10")
         << QStringLiteral("-o") << QStringLiteral("StrictHostKeyChecking=accept-new")
         << QStringLiteral("-o") << QStringLiteral("ServerAliveInterval=10")
         << QStringLiteral("-o") << QStringLiteral("ServerAliveCountMax=2");

    if (!target.keyPath.trimmed().isEmpty()) {
        args << QStringLiteral("-i") << target.keyPath.trimmed()
             << QStringLiteral("-o") << QStringLiteral("IdentitiesOnly=yes");
    }

    if (!target.password.isEmpty()) {
        if (!askpassDir.isValid()) {
            res.stderrText = QStringLiteral("无法创建临时 SSH 鉴权目录");
            return res;
        }
        ::chmod(askpassDir.path().toUtf8().constData(), 0700);
        const QString scriptPath = QDir(askpassDir.path()).filePath(QStringLiteral("askpass.sh"));
        QFile f(scriptPath);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            res.stderrText = QStringLiteral("无法写入临时 SSH 鉴权脚本");
            return res;
        }
        f.write("#!/bin/sh\nprintf '%s\\n' \"$TW_SSH_PASS\"\n");
        f.close();
        ::chmod(scriptPath.toUtf8().constData(), 0700);

        env.insert(QStringLiteral("TW_SSH_PASS"), target.password);
        env.insert(QStringLiteral("SSH_ASKPASS"), scriptPath);
        env.insert(QStringLiteral("SSH_ASKPASS_REQUIRE"), QStringLiteral("force"));
        env.insert(QStringLiteral("DISPLAY"), QStringLiteral("tw:0"));
        args << QStringLiteral("-o") << QStringLiteral("BatchMode=no")
             << QStringLiteral("-o") << QStringLiteral("NumberOfPasswordPrompts=1");
    } else {
        args << QStringLiteral("-o") << QStringLiteral("BatchMode=yes");
    }

    const QString dest = target.user.trimmed().isEmpty()
        ? target.host.trimmed()
        : QStringLiteral("%1@%2").arg(target.user.trimmed(), target.host.trimmed());
    args << QStringLiteral("--") << dest << remoteCmd;

    SshSessionProcess proc;
    proc.setProcessEnvironment(env);
    proc.start(QStringLiteral("ssh"), args);
    if (!proc.waitForStarted(5000)) {
        res.stderrText = QStringLiteral("无法启动 ssh 客户端: %1").arg(proc.errorString());
        return res;
    }

    QElapsedTimer timer;
    timer.start();
    while (proc.state() != QProcess::NotRunning) {
        if (isCanceled && isCanceled()) {
            const qint64 pid = proc.processId();
            if (pid > 0) ::kill(-static_cast<pid_t>(pid), SIGKILL);
            proc.waitForFinished(1000);
            res.stderrText = QStringLiteral("操作已取消");
            return res;
        }
        if (timer.elapsed() > timeoutMs) {
            const qint64 pid = proc.processId();
            if (pid > 0) ::kill(-static_cast<pid_t>(pid), SIGKILL);
            proc.waitForFinished(1000);
            res.stderrText = QStringLiteral("SSH 命令执行超时（%1 秒）").arg(timeoutMs / 1000);
            return res;
        }
        proc.waitForFinished(100);
    }

    res.exitCode = proc.exitCode();
    res.stdoutBytes = proc.readAllStandardOutput();
    res.stderrText = QString::fromUtf8(proc.readAllStandardError()).trimmed();
    if (!target.password.isEmpty() && !res.stderrText.isEmpty())
        res.stderrText.replace(target.password, QStringLiteral("***"));
    res.ok = (proc.exitStatus() == QProcess::NormalExit && res.exitCode == 0);
    return res;
}

struct ManifestEntry
{
    QString relPath;
    bool isDir = false;
    qint64 size = 0;
    qint64 mtimeSecs = 0;
    QString digest;
};

bool matchesIgnore(const QString &relPath, const QStringList &patterns)
{
    const QStringList parts = relPath.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    for (const QString &pat : patterns) {
        if (pat.isEmpty()) continue;
        const QRegularExpression re(QRegularExpression::wildcardToRegularExpression(pat));
        if (re.match(relPath).hasMatch()) return true;
        for (const QString &seg : parts) {
            if (re.match(seg).hasMatch()) return true;
        }
    }
    return false;
}

QString computeLocalDigest(const QString &absPath, FolderCompareMode mode)
{
    if (mode == FolderCompareMode::SizeAndTime)
        return QString();
    QFile f(absPath);
    if (!f.open(QIODevice::ReadOnly))
        return QString();
    QCryptographicHash hash(mode == FolderCompareMode::ContentSha256
                                ? QCryptographicHash::Sha256
                                : QCryptographicHash::Md5);
    if (!hash.addData(&f))
        return QString();
    return QString::fromLatin1(hash.result().toHex());
}

bool collectLocalManifest(const QString &localDir,
                          const FolderCompareOptions &options,
                          QMap<QString, ManifestEntry> *out,
                          const std::function<bool()> &isCanceled,
                          QString *errorOut)
{
    const QFileInfo rootInfo(localDir);
    if (!rootInfo.exists() || !rootInfo.isDir()) {
        if (errorOut) *errorOut = QStringLiteral("本地目录不存在: %1").arg(localDir);
        return false;
    }
    const QDir root(rootInfo.canonicalFilePath().isEmpty() ? rootInfo.absoluteFilePath()
                                                           : rootInfo.canonicalFilePath());
    QDirIterator it(root.absolutePath(),
                    QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        if (isCanceled && isCanceled())
            return false;
        it.next();
        const QFileInfo fi = it.fileInfo();
        const QString rel = root.relativeFilePath(fi.absoluteFilePath());
        if (rel.isEmpty() || matchesIgnore(rel, options.ignorePatterns))
            continue;
        ManifestEntry me;
        me.relPath = rel;
        me.isDir = fi.isDir();
        me.size = fi.isDir() ? 0 : fi.size();
        me.mtimeSecs = fi.lastModified().toSecsSinceEpoch();
        if (!fi.isDir() && options.mode != FolderCompareMode::SizeAndTime)
            me.digest = computeLocalDigest(fi.absoluteFilePath(), options.mode);
        out->insert(rel, me);
    }
    return true;
}

bool collectRemoteManifest(const RemoteTarget &target,
                           const FolderCompareOptions &options,
                           QMap<QString, ManifestEntry> *out,
                           const std::function<bool()> &isCanceled,
                           QString *errorOut)
{
    const QString path = target.remotePath.trimmed();
    if (path.isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("远程目录路径不能为空");
        return false;
    }

    const QString hashTool = (options.mode == FolderCompareMode::ContentSha256)
        ? QStringLiteral("sha256sum")
        : (options.mode == FolderCompareMode::ContentMd5 ? QStringLiteral("md5sum") : QString());

    QString script;
    script += QStringLiteral("ROOT=%1; ").arg(shellQuote(path));
    script += QStringLiteral("[ -d \"$ROOT\" ] || { echo 'NOT_A_DIR' >&2; exit 2; }; ");
    script += QStringLiteral("cd \"$ROOT\" || exit 2; ");
    if (hashTool.isEmpty()) {
        script += QStringLiteral(
            "find . -mindepth 1 \\( -type d -o -type f \\) -print0 | "
            "while IFS= read -r -d '' p; do "
            "rel=\"${p#./}\"; "
            "if [ -d \"$p\" ]; then printf 'D\\t0\\t0\\t\\t%s\\n' \"$rel\"; "
            "else sz=$(stat -c '%s' \"$p\" 2>/dev/null || echo 0); "
            "mt=$(stat -c '%Y' \"$p\" 2>/dev/null || echo 0); "
            "printf 'F\\t%s\\t%s\\t\\t%s\\n' \"$sz\" \"$mt\" \"$rel\"; fi; "
            "done");
    } else {
        script += QStringLiteral(
            "find . -mindepth 1 \\( -type d -o -type f \\) -print0 | "
            "while IFS= read -r -d '' p; do "
            "rel=\"${p#./}\"; "
            "if [ -d \"$p\" ]; then printf 'D\\t0\\t0\\t\\t%s\\n' \"$rel\"; "
            "else sz=$(stat -c '%s' \"$p\" 2>/dev/null || echo 0); "
            "mt=$(stat -c '%Y' \"$p\" 2>/dev/null || echo 0); "
            "dg=$(%1 -- \"$p\" 2>/dev/null | awk '{print $1}'); "
            "printf 'F\\t%s\\t%s\\t%s\\t%s\\n' \"$sz\" \"$mt\" \"$dg\" \"$rel\"; fi; "
            "done").arg(hashTool);
    }

    const SshExecResult res = runSshCommand(target, script, 60000, isCanceled);
    if (!res.ok) {
        if (errorOut) {
            *errorOut = res.stderrText.isEmpty()
                ? QStringLiteral("扫描远程目录失败（退出码 %1）").arg(res.exitCode)
                : res.stderrText;
        }
        return false;
    }

    const QString text = QString::fromUtf8(res.stdoutBytes);
    const QStringList lines = text.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    for (const QString &line : lines) {
        const QStringList cols = line.split(QLatin1Char('\t'));
        if (cols.size() < 5) continue;
        const QString rel = cols.mid(4).join(QLatin1Char('\t'));
        if (rel.isEmpty() || matchesIgnore(rel, options.ignorePatterns))
            continue;
        ManifestEntry me;
        me.relPath = rel;
        me.isDir = (cols.at(0) == QLatin1String("D"));
        me.size = cols.at(1).toLongLong();
        me.mtimeSecs = cols.at(2).toLongLong();
        me.digest = cols.at(3).trimmed();
        out->insert(rel, me);
    }
    return true;
}

} // namespace

bool RemoteTarget::isValid(QString *error) const
{
    const QString h = host.trimmed();
    if (h.isEmpty() || h.startsWith(QLatin1Char('-')) || hasForbiddenChars(h)) {
        if (error) *error = QStringLiteral("无效的远程主机地址");
        return false;
    }
    const QString u = user.trimmed();
    if (!u.isEmpty() && (u.startsWith(QLatin1Char('-')) || hasForbiddenChars(u))) {
        if (error) *error = QStringLiteral("无效的 SSH 用户名");
        return false;
    }
    if (port < 1 || port > 65535) {
        if (error) *error = QStringLiteral("SSH 端口必须在 1–65535 之间");
        return false;
    }
    return true;
}

QString RemoteTarget::displayLabel() const
{
    const QString u = user.trimmed().isEmpty() ? QString() : (user.trimmed() + QLatin1Char('@'));
    const QString p = (port == 22) ? QString() : (QLatin1Char(':') + QString::number(port));
    return QStringLiteral("ssh://%1%2%3%4").arg(u, host.trimmed(), p, remotePath.trimmed());
}

bool testRemoteConnection(const RemoteTarget &target, QString *messageOut, int timeoutMs)
{
    QString cmd = QStringLiteral("printf 'OK:%s:%s' \"$(hostname)\" \"$(uname -m)\"");
    if (!target.remotePath.trimmed().isEmpty()) {
        cmd += QStringLiteral("; P=%1; if [ -d \"$P\" ]; then printf ':DIR'; "
                              "elif [ -f \"$P\" ]; then printf ':FILE'; "
                              "else printf ':MISSING'; fi").arg(shellQuote(target.remotePath.trimmed()));
    }
    const SshExecResult res = runSshCommand(target, cmd, timeoutMs);
    if (!res.ok) {
        if (messageOut)
            *messageOut = res.stderrText.isEmpty() ? QStringLiteral("SSH 连接失败") : res.stderrText;
        return false;
    }
    const QString out = QString::fromUtf8(res.stdoutBytes).trimmed();
    if (messageOut)
        *messageOut = QStringLiteral("连接成功（%1）").arg(out);
    return true;
}

bool listRemoteDirectory(const RemoteTarget &target,
                         QString *resolvedPathOut,
                         QString *parentPathOut,
                         QVector<RemoteFsEntry> *entriesOut,
                         QString *errorOut,
                         int timeoutMs)
{
    const QString reqPath = target.remotePath.trimmed();
    QString script;
    if (reqPath.isEmpty()) {
        script = QStringLiteral("TARGET=\"$HOME\"; ");
    } else {
        script = QStringLiteral("TARGET=%1; ").arg(shellQuote(reqPath));
    }
    script += QStringLiteral(
        "cd \"$TARGET\" 2>/dev/null || { echo 'DIR_NOT_FOUND' >&2; exit 2; }; "
        "CUR=$(pwd); PAR=$(dirname \"$CUR\"); "
        "printf 'CUR\\t%s\\nPAR\\t%s\\n' \"$CUR\" \"$PAR\"; "
        "LC_ALL=C ls -1A \"$CUR\" 2>/dev/null | head -n 500 | while IFS= read -r name; do "
        "full=\"$CUR/$name\"; "
        "[ \"$CUR\" = \"/\" ] && full=\"/$name\"; "
        "t='F'; [ -d \"$full\" ] && t='D'; "
        "l='0'; [ -L \"$full\" ] && l='1'; "
        "sz=$(stat -L -c '%s' \"$full\" 2>/dev/null || echo 0); "
        "mt=$(stat -L -c '%y' \"$full\" 2>/dev/null | cut -d. -f1); "
        "printf 'E\\t%s\\t%s\\t%s\\t%s\\t%s\\n' \"$t\" \"$l\" \"$sz\" \"$mt\" \"$name\"; "
        "done");

    const SshExecResult res = runSshCommand(target, script, timeoutMs);
    if (!res.ok) {
        if (errorOut)
            *errorOut = res.stderrText.isEmpty() ? QStringLiteral("无法读取远程目录") : res.stderrText;
        return false;
    }

    QString curPath;
    QString parPath;
    QVector<RemoteFsEntry> dirs;
    QVector<RemoteFsEntry> files;

    const QStringList lines = QString::fromUtf8(res.stdoutBytes).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    for (const QString &line : lines) {
        const QStringList cols = line.split(QLatin1Char('\t'));
        if (cols.size() >= 2 && cols.at(0) == QLatin1String("CUR")) {
            curPath = cols.at(1);
        } else if (cols.size() >= 2 && cols.at(0) == QLatin1String("PAR")) {
            parPath = cols.at(1);
        } else if (cols.size() >= 6 && cols.at(0) == QLatin1String("E")) {
            RemoteFsEntry e;
            e.isDir = (cols.at(1) == QLatin1String("D"));
            e.isSymlink = (cols.at(2) == QLatin1String("1"));
            e.size = cols.at(3).toLongLong();
            e.mtime = cols.at(4);
            e.name = cols.mid(5).join(QLatin1Char('\t'));
            e.path = (curPath == QLatin1String("/"))
                ? (QLatin1Char('/') + e.name)
                : (curPath + QLatin1Char('/') + e.name);
            if (e.isDir) dirs.append(e);
            else files.append(e);
        }
    }

    if (resolvedPathOut) *resolvedPathOut = curPath;
    if (parentPathOut) *parentPathOut = (parPath == curPath) ? QString() : parPath;
    if (entriesOut) {
        entriesOut->clear();
        entriesOut->reserve(dirs.size() + files.size());
        for (const auto &d : dirs) entriesOut->append(d);
        for (const auto &f : files) entriesOut->append(f);
    }
    return true;
}

bool readRemoteTextFile(const RemoteTarget &target,
                        QString *contentOut,
                        TextEncoding *detectedEncodingOut,
                        QString *errorOut,
                        int timeoutMs)
{
    const QString path = target.remotePath.trimmed();
    if (path.isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("远程文件路径不能为空");
        return false;
    }

    const QString cmd = QStringLiteral(
        "P=%1; [ -f \"$P\" ] || { echo 'FILE_NOT_FOUND' >&2; exit 2; }; "
        "SZ=$(stat -L -c '%%s' \"$P\" 2>/dev/null || echo 0); "
        "[ \"$SZ\" -le %2 ] || { echo 'FILE_TOO_LARGE (>4MiB)' >&2; exit 3; }; "
        "cat -- \"$P\"")
        .arg(shellQuote(path))
        .arg(kMaxRemoteReadBytes);

    const SshExecResult res = runSshCommand(target, cmd, timeoutMs);
    if (!res.ok) {
        if (errorOut)
            *errorOut = res.stderrText.isEmpty() ? QStringLiteral("读取远程文件失败") : res.stderrText;
        return false;
    }

    TextEncoding detected = TextEncoding::Utf8;
    const QString text = decodeBytes(res.stdoutBytes, TextEncoding::Auto, &detected);
    if (contentOut) *contentOut = text;
    if (detectedEncodingOut) *detectedEncodingOut = detected;
    return true;
}

FolderCompareResult compareFoldersMixed(
    bool leftIsRemote,
    const QString &leftLocalDir,
    const RemoteTarget &leftRemote,
    bool rightIsRemote,
    const QString &rightLocalDir,
    const RemoteTarget &rightRemote,
    const FolderCompareOptions &options,
    const std::function<bool()> &isCanceled,
    QString *errorOut)
{
    if (!leftIsRemote && !rightIsRemote)
        return compareFolders(leftLocalDir, rightLocalDir, options, isCanceled);

    QElapsedTimer timer;
    timer.start();

    FolderCompareResult result;
    result.mode = options.mode;

    QMap<QString, ManifestEntry> leftMap;
    QMap<QString, ManifestEntry> rightMap;

    const bool leftOk = leftIsRemote
        ? collectRemoteManifest(leftRemote, options, &leftMap, isCanceled, errorOut)
        : collectLocalManifest(leftLocalDir, options, &leftMap, isCanceled, errorOut);
    if (!leftOk) {
        result.canceled = isCanceled && isCanceled();
        return result;
    }

    const bool rightOk = rightIsRemote
        ? collectRemoteManifest(rightRemote, options, &rightMap, isCanceled, errorOut)
        : collectLocalManifest(rightLocalDir, options, &rightMap, isCanceled, errorOut);
    if (!rightOk) {
        result.canceled = isCanceled && isCanceled();
        return result;
    }

    QSet<QString> allKeys;
    for (auto it = leftMap.cbegin(); it != leftMap.cend(); ++it) allKeys.insert(it.key());
    for (auto it = rightMap.cbegin(); it != rightMap.cend(); ++it) allKeys.insert(it.key());

    QStringList sortedKeys = allKeys.values();
    sortedKeys.sort(Qt::CaseInsensitive);

    for (const QString &rel : sortedKeys) {
        const bool hasL = leftMap.contains(rel);
        const bool hasR = rightMap.contains(rel);
        FolderEntry e;
        e.relPath = rel;
        e.leftExists = hasL;
        e.rightExists = hasR;

        if (hasL) {
            const auto &lm = leftMap.value(rel);
            e.isDir = lm.isDir;
            e.leftSize = lm.size;
            e.leftMtime = QDateTime::fromSecsSinceEpoch(lm.mtimeSecs);
            e.leftMd5 = lm.digest;
        }
        if (hasR) {
            const auto &rm = rightMap.value(rel);
            e.isDir = e.isDir || rm.isDir;
            e.rightSize = rm.size;
            e.rightMtime = QDateTime::fromSecsSinceEpoch(rm.mtimeSecs);
            e.rightMd5 = rm.digest;
        }

        if (hasL && !hasR) {
            e.status = FolderEntryStatus::LeftOnly;
            ++result.leftOnlyCount;
        } else if (!hasL && hasR) {
            e.status = FolderEntryStatus::RightOnly;
            ++result.rightOnlyCount;
        } else if (e.isDir) {
            e.status = FolderEntryStatus::Same;
            ++result.sameCount;
        } else if (options.mode != FolderCompareMode::SizeAndTime) {
            if (!e.leftMd5.isEmpty() && e.leftMd5 == e.rightMd5) {
                e.status = FolderEntryStatus::Same;
                ++result.sameCount;
                ++result.md5SameCount;
            } else {
                e.status = FolderEntryStatus::Different;
                ++result.diffCount;
                ++result.md5DiffCount;
            }
        } else {
            const qint64 dt = e.leftMtime.secsTo(e.rightMtime);
            if (e.leftSize == e.rightSize && qAbs(dt) <= options.timeToleranceSecs) {
                e.status = FolderEntryStatus::Same;
                ++result.sameCount;
            } else if (dt < -options.timeToleranceSecs) {
                e.status = FolderEntryStatus::LeftNewer;
                ++result.diffCount;
            } else if (dt > options.timeToleranceSecs) {
                e.status = FolderEntryStatus::RightNewer;
                ++result.diffCount;
            } else {
                e.status = FolderEntryStatus::Different;
                ++result.diffCount;
            }
        }
        result.entries.append(e);
    }

    result.elapsedMs = timer.elapsed();
    return result;
}

} // namespace cmp
} // namespace tw
