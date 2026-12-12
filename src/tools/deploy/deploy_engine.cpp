#include "tools/deploy/deploy_engine.h"

#include "core/process_env.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QMutexLocker>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QTextCodec>
#include <QTextStream>
#include <QUuid>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>

#ifdef Q_OS_UNIX
#include <fcntl.h>
#include <poll.h>
#include <pwd.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>
#endif

namespace tw {
namespace dep {
namespace {

// 完整保留文件/目录/软链接属性：POSIX 权限位（含 +x/setuid/setgid/sticky）、纳秒级 atime/mtime 及尽力保留 uid/gid。
void copyPosixAttributes(const QString &srcPath, const QString &dstPath)
{
#ifdef Q_OS_UNIX
    const QByteArray srcB = QFile::encodeName(srcPath);
    const QByteArray dstB = QFile::encodeName(dstPath);
    struct stat st;
    if (::lstat(srcB.constData(), &st) != 0)
        return;

    // 非 root 用户可能无权改属主，忽略返回值（尽力保留）
    if (::lchown(dstB.constData(), st.st_uid, st.st_gid) != 0) {
        // best-effort
    }

    if (!S_ISLNK(st.st_mode))
        ::chmod(dstB.constData(), st.st_mode & 07777);

    struct timespec times[2];
#ifdef Q_OS_DARWIN
    times[0] = st.st_atimespec;
    times[1] = st.st_mtimespec;
#else
    times[0] = st.st_atim;
    times[1] = st.st_mtim;
#endif
    ::utimensat(AT_FDCWD, dstB.constData(), times, AT_SYMLINK_NOFOLLOW);
#else
    const QFileInfo fi(srcPath);
    if (!fi.isSymLink())
        QFile::setPermissions(dstPath, fi.permissions());
#endif
}

bool isZipArchive(const QString &path)
{
    return path.endsWith(QStringLiteral(".zip"), Qt::CaseInsensitive);
}

bool isSafeRelativeArchiveEntry(const QString &entry)
{
    if (entry.isEmpty())
        return false;
    if (entry.startsWith(QLatin1Char('/')) || entry.startsWith(QLatin1Char('\\')))
        return false;
    const QStringList parts = entry.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    for (const QString &p : parts) {
        if (p == QLatin1String(".."))
            return false;
    }
    return true;
}

QString normalizeCleanPath(const QString &path)
{
    return QDir::cleanPath(path.trimmed());
}

bool runProcessWithCancel(const QString &program, const QStringList &args,
                          const std::function<bool()> &isCanceled,
                          QByteArray *stdOut, QByteArray *stdErr,
                          bool *wasCanceled, QString *error)
{
    QProcess proc;
    proc.setProcessEnvironment(tw::cleanHostProcessEnvironment());
    proc.start(program, args);
    if (!proc.waitForStarted(5000)) {
        if (error)
            *error = QStringLiteral("无法启动命令 %1：%2").arg(program, proc.errorString());
        return false;
    }

    QByteArray outBuf;
    QByteArray errBuf;
    auto drainPipes = [&]() {
        const QByteArray chunkOut = proc.readAllStandardOutput();
        if (!chunkOut.isEmpty() && stdOut)
            outBuf.append(chunkOut);
        const QByteArray chunkErr = proc.readAllStandardError();
        if (!chunkErr.isEmpty())
            errBuf.append(chunkErr);
    };

    // 必须持续排空 stdout/stderr 管道，否则大压缩包输出超过 64KB Linux 管道缓冲会引发永久死锁。
    while (proc.state() != QProcess::NotRunning) {
        proc.waitForReadyRead(80);
        drainPipes();
        if (isCanceled && isCanceled()) {
            proc.terminate();
            if (!proc.waitForFinished(1000))
                proc.kill();
            proc.waitForFinished(500);
            drainPipes();
            if (wasCanceled)
                *wasCanceled = true;
            if (error)
                *error = QStringLiteral("已取消执行命令 %1").arg(program);
            return false;
        }
        if (proc.state() != QProcess::NotRunning && proc.waitForFinished(40))
            break;
    }
    drainPipes();

    if (stdOut)
        *stdOut = outBuf;
    if (stdErr)
        *stdErr = errBuf;
    if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
        if (error) {
            const QString errTxt = QString::fromLocal8Bit(errBuf).trimmed();
            *error = QStringLiteral("命令 %1 执行失败（退出码 %2）%3")
                         .arg(program)
                         .arg(proc.exitCode())
                         .arg(errTxt.isEmpty() ? QString() : QStringLiteral("：%1").arg(errTxt));
        }
        return false;
    }
    return true;
}

QString shellQuote(const QString &raw)
{
    QString out = raw;
    out.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
    return QLatin1Char('\'') + out + QLatin1Char('\'');
}

#ifdef Q_OS_UNIX
bool runSuViaPty(const QString &user, const QString &password, const QString &shellCmd,
                 const std::function<bool()> &isCanceled,
                 QByteArray *output, bool *wasCanceled, int *outExitCode, QString *error)
{
    const int masterFd = ::posix_openpt(O_RDWR | O_NOCTTY);
    if (masterFd < 0) {
        if (error)
            *error = QStringLiteral("无法创建伪终端 (posix_openpt)");
        return false;
    }
    if (::grantpt(masterFd) != 0 || ::unlockpt(masterFd) != 0) {
        ::close(masterFd);
        if (error)
            *error = QStringLiteral("伪终端初始化失败 (grantpt/unlockpt)");
        return false;
    }
    const char *slavePath = ::ptsname(masterFd);
    if (!slavePath) {
        ::close(masterFd);
        if (error)
            *error = QStringLiteral("无法获取伪终端路径 (ptsname)");
        return false;
    }

    const QByteArray userB = user.toLocal8Bit();
    const QByteArray cmdB = shellCmd.toLocal8Bit();
    const pid_t pid = ::fork();
    if (pid < 0) {
        ::close(masterFd);
        if (error)
            *error = QStringLiteral("fork 子进程失败");
        return false;
    }
    if (pid == 0) {
        ::close(masterFd);
        ::setsid();
        const int slaveFd = ::open(slavePath, O_RDWR);
        if (slaveFd < 0)
            _exit(126);
#ifdef TIOCSCTTY
        ::ioctl(slaveFd, TIOCSCTTY, 0);
#endif
        struct termios tio;
        if (::tcgetattr(slaveFd, &tio) == 0) {
            tio.c_lflag &= ~static_cast<tcflag_t>(ECHO);
            ::tcsetattr(slaveFd, TCSANOW, &tio);
        }
        ::dup2(slaveFd, STDIN_FILENO);
        ::dup2(slaveFd, STDOUT_FILENO);
        ::dup2(slaveFd, STDERR_FILENO);
        if (slaveFd > STDERR_FILENO)
            ::close(slaveFd);

        ::setenv("LC_ALL", "C", 1);
        ::setenv("LANG", "C", 1);
        if (::getenv("TENGWANGGE_BUNDLED_APP_DIR")) {
            ::unsetenv("LD_LIBRARY_PATH");
            ::unsetenv("QT_PLUGIN_PATH");
            ::unsetenv("QT_QPA_PLATFORM_PLUGIN_PATH");
            ::unsetenv("TENGWANGGE_BUNDLED_APP_DIR");
        }
        ::execlp("su", "su", userB.constData(), "-c", cmdB.constData(), static_cast<char *>(nullptr));
        _exit(127);
    }

    const int flags = ::fcntl(masterFd, F_GETFL, 0);
    if (flags >= 0)
        ::fcntl(masterFd, F_SETFL, flags | O_NONBLOCK);

    QByteArray acc;
    bool sentPwd = false;
    QElapsedTimer waitTimer;
    waitTimer.start();
    int status = 0;
    bool exited = false;

    while (!exited) {
        struct pollfd pfd;
        pfd.fd = masterFd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        const int pr = ::poll(&pfd, 1, 80);
        if (pr > 0 && (pfd.revents & POLLIN)) {
            char buf[2048];
            const ssize_t n = ::read(masterFd, buf, sizeof(buf));
            if (n > 0) {
                acc.append(buf, static_cast<int>(n));
                if (!sentPwd && (acc.contains("Password") || acc.contains("password") || acc.contains("密码") || acc.contains(":"))) {
                    const QByteArray pwdLine = password.toLocal8Bit() + "\n";
                    if (::write(masterFd, pwdLine.constData(), static_cast<size_t>(pwdLine.size())) >= 0)
                        sentPwd = true;
                }
            }
        } else if (!sentPwd && waitTimer.elapsed() >= 250) {
            const QByteArray pwdLine = password.toLocal8Bit() + "\n";
            if (::write(masterFd, pwdLine.constData(), static_cast<size_t>(pwdLine.size())) >= 0)
                sentPwd = true;
        }

        if (isCanceled && isCanceled()) {
            ::kill(pid, SIGTERM);
            ::waitpid(pid, &status, 0);
            ::close(masterFd);
            if (wasCanceled)
                *wasCanceled = true;
            if (error)
                *error = QStringLiteral("已取消提权命令执行");
            return false;
        }

        const pid_t wr = ::waitpid(pid, &status, WNOHANG);
        if (wr == pid)
            exited = true;
    }

    // 排空剩余输出
    char tail[2048];
    for (;;) {
        const ssize_t n = ::read(masterFd, tail, sizeof(tail));
        if (n <= 0)
            break;
        acc.append(tail, static_cast<int>(n));
    }
    ::close(masterFd);

    if (output)
        *output = acc;
    const int code = WIFEXITED(status) ? WEXITSTATUS(status) : 1;
    if (outExitCode)
        *outExitCode = code;
    if (code != 0) {
        if (error) {
            QString msg = QString::fromLocal8Bit(acc).trimmed();
            msg.remove(QStringLiteral("Password:"));
            msg = msg.trimmed();
            *error = QStringLiteral("以用户 %1 执行失败（退出码 %2）%3")
                         .arg(user)
                         .arg(code)
                         .arg(msg.isEmpty() ? QString() : QStringLiteral("：%1").arg(msg));
        }
        return false;
    }
    return true;
}
#endif

QString redactSecret(QString text, const QString &secret)
{
    if (!secret.isEmpty() && text.contains(secret))
        text.replace(secret, QStringLiteral("***"));
    return text;
}

bool isSafeShellIdentifier(const QString &name)
{
    if (name.isEmpty())
        return false;
    const QChar c0 = name.at(0);
    if (!c0.isLetter() && c0 != QLatin1Char('_'))
        return false;
    for (int i = 1; i < name.size(); ++i) {
        const QChar ch = name.at(i);
        if (!ch.isLetterOrNumber() && ch != QLatin1Char('_'))
            return false;
    }
    return true;
}

// 以指定系统用户执行 shell 命令：优先通过 POSIX PTY 调用 su（支持 root 密码且不依赖 sudoers），
// 仅当 su 认证失败（命令尚未启动）时才自动回退尝试 sudo -S -u <user>；
// 若 su 已认证并执行了命令但命令本身退出码非 0，则直接返回失败，绝不二次执行。
bool runShellAsUser(const QString &user, const QString &password, const QString &shellCmd,
                    const std::function<bool()> &isCanceled,
                    QByteArray *stdOut, QByteArray *stdErr,
                    bool *wasCanceled, QString *error)
{
#ifdef Q_OS_UNIX
    static const QByteArray kAuthSentinel = QByteArrayLiteral("__TW_SU_AUTH_OK_9F3A__");
    const QString wrappedCmd = QStringLiteral("printf '%1\\n'; %2")
                                   .arg(QString::fromLatin1(kAuthSentinel), shellCmd);
    QByteArray suOut;
    int suCode = 0;
    QString suErr;
    const bool suOk = runSuViaPty(user, password, wrappedCmd, isCanceled, &suOut, wasCanceled, &suCode, &suErr);

    const int sentinelPos = suOut.indexOf(kAuthSentinel);
    const bool suAuthenticated = (sentinelPos >= 0);
    QByteArray cleanSuOut = suOut;
    if (suAuthenticated) {
        int after = sentinelPos + kAuthSentinel.size();
        while (after < cleanSuOut.size() && (cleanSuOut.at(after) == '\r' || cleanSuOut.at(after) == '\n'))
            ++after;
        cleanSuOut = cleanSuOut.mid(after);
    }

    if (suOk) {
        if (stdOut)
            *stdOut = cleanSuOut;
        return true;
    }
    if ((wasCanceled && *wasCanceled) || suAuthenticated) {
        if (stdOut && suAuthenticated)
            *stdOut = cleanSuOut;
        if (error) {
            QString msg = QString::fromLocal8Bit(cleanSuOut).trimmed();
            msg = redactSecret(msg, password);
            *error = suAuthenticated
                ? QStringLiteral("以用户 %1 执行失败（退出码 %2）%3")
                      .arg(user)
                      .arg(suCode)
                      .arg(msg.isEmpty() ? QString() : QStringLiteral("：%1").arg(msg))
                : redactSecret(suErr, password);
        }
        return false;
    }

    // 仅当 su 认证本身未通过（命令未启动）时，回退尝试 sudo -S -k -p "" -u <user>
    QProcess proc;
    proc.setProcessEnvironment(tw::cleanHostProcessEnvironment());
    proc.start(QStringLiteral("sudo"),
               {QStringLiteral("-S"), QStringLiteral("-k"), QStringLiteral("-p"), QString(),
                QStringLiteral("-u"), user, QStringLiteral("--"),
                QStringLiteral("sh"), QStringLiteral("-c"), shellCmd});
    if (!proc.waitForStarted(5000)) {
        if (error)
            *error = redactSecret(suErr, password);
        return false;
    }
    const QByteArray pwdLine = password.toLocal8Bit() + "\n";
    proc.write(pwdLine);
    proc.closeWriteChannel();

    QByteArray outBuf;
    QByteArray errBuf;
    auto drain = [&]() {
        const QByteArray co = proc.readAllStandardOutput();
        if (!co.isEmpty() && stdOut)
            outBuf.append(co);
        const QByteArray ce = proc.readAllStandardError();
        if (!ce.isEmpty())
            errBuf.append(ce);
    };
    while (proc.state() != QProcess::NotRunning) {
        proc.waitForReadyRead(80);
        drain();
        if (isCanceled && isCanceled()) {
            proc.terminate();
            if (!proc.waitForFinished(1000))
                proc.kill();
            proc.waitForFinished(500);
            drain();
            if (wasCanceled)
                *wasCanceled = true;
            if (error)
                *error = QStringLiteral("已取消提权命令执行");
            return false;
        }
        if (proc.state() != QProcess::NotRunning && proc.waitForFinished(40))
            break;
    }
    drain();
    if (stdOut)
        *stdOut = outBuf;
    if (stdErr)
        *stdErr = errBuf;
    if (proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0)
        return true;

    if (error) {
        const QString sudoMsg = redactSecret(QString::fromLocal8Bit(errBuf).trimmed(), password);
        *error = redactSecret(suErr, password)
                 + (sudoMsg.isEmpty() ? QString() : QStringLiteral(" | sudo回退失败：%1").arg(sudoMsg));
    }
    return false;
#else
    Q_UNUSED(user);
    Q_UNUSED(password);
    Q_UNUSED(shellCmd);
    Q_UNUSED(isCanceled);
    Q_UNUSED(stdOut);
    Q_UNUSED(stdErr);
    Q_UNUSED(wasCanceled);
    if (error)
        *error = QStringLiteral("当前平台不支持切换系统用户执行");
    return false;
#endif
}

bool backupExistingTarget(const QString &targetPath, const QString &backupRoot,
                          QString *outBackupPath, QString *error)
{
    if (outBackupPath)
        outBackupPath->clear();
    if (backupRoot.isEmpty())
        return true;
    QFileInfo dstInfo(targetPath);
    if (!dstInfo.exists() && !dstInfo.isSymLink())
        return true;

    QString rel = targetPath;
    while (rel.startsWith(QLatin1Char('/')))
        rel.remove(0, 1);
    if (rel.isEmpty())
        rel = dstInfo.fileName();

    const QString backupPath = QDir(backupRoot).filePath(rel);
    const QFileInfo bakInfo(backupPath);
    if (!bakInfo.dir().exists() && !bakInfo.dir().mkpath(QStringLiteral("."))) {
        if (error)
            *error = QStringLiteral("无法创建备份目录：%1").arg(bakInfo.dir().absolutePath());
        return false;
    }
    if (QFileInfo(backupPath).exists() || QFileInfo(backupPath).isSymLink())
        QFile::remove(backupPath);

    if (dstInfo.isSymLink()) {
        if (!QFile::link(dstInfo.symLinkTarget(), backupPath)) {
            if (error)
                *error = QStringLiteral("备份软链接失败：%1").arg(targetPath);
            return false;
        }
        copyPosixAttributes(targetPath, backupPath);
        if (outBackupPath)
            *outBackupPath = backupPath;
        return true;
    }
    if (!QFile::copy(targetPath, backupPath)) {
        if (error)
            *error = QStringLiteral("备份原文件失败：%1 -> %2").arg(targetPath, backupPath);
        return false;
    }
    QFile::setPermissions(backupPath, dstInfo.permissions());
    copyPosixAttributes(targetPath, backupPath);
    if (outBackupPath)
        *outBackupPath = backupPath;
    return true;
}

bool copySingleFilePreservingMeta(const QString &srcPath, const QString &dstPath,
                                  bool overwrite, const QString &backupRoot,
                                  QVector<FileRollbackEntry> *rollbackEntries,
                                  QString *error)
{
    const QFileInfo srcInfo(srcPath);
    if (!srcInfo.exists() && !srcInfo.isSymLink()) {
        if (error)
            *error = QStringLiteral("源文件不存在：%1").arg(srcPath);
        return false;
    }

    const QFileInfo dstInfo(dstPath);
    if (!dstInfo.dir().exists() && !dstInfo.dir().mkpath(QStringLiteral("."))) {
        if (error)
            *error = QStringLiteral("无法创建目标目录：%1").arg(dstInfo.dir().absolutePath());
        return false;
    }

    const bool existedBefore = dstInfo.exists() || dstInfo.isSymLink();
    QString backupPath;
    if (existedBefore) {
        if (!overwrite)
            return true;
        if (!backupExistingTarget(dstPath, backupRoot, &backupPath, error))
            return false;
        if (!QFile::remove(dstPath)) {
            if (error)
                *error = QStringLiteral("无法覆盖已有目标文件（可能无写权限）：%1").arg(dstPath);
            return false;
        }
    }

    if (srcInfo.isSymLink()) {
        if (!QFile::link(srcInfo.symLinkTarget(), dstPath)) {
            if (error)
                *error = QStringLiteral("创建软链接失败：%1 -> %2").arg(dstPath, srcInfo.symLinkTarget());
            return false;
        }
        copyPosixAttributes(srcPath, dstPath);
        if (rollbackEntries)
            rollbackEntries->append(FileRollbackEntry{dstPath, existedBefore, backupPath});
        return true;
    }

    if (!QFile::copy(srcPath, dstPath)) {
        if (error)
            *error = QStringLiteral("拷贝文件失败：%1 -> %2").arg(srcPath, dstPath);
        return false;
    }
    QFile::setPermissions(dstPath, srcInfo.permissions());
    copyPosixAttributes(srcPath, dstPath);
    if (rollbackEntries)
        rollbackEntries->append(FileRollbackEntry{dstPath, existedBefore, backupPath});
    return true;
}

QJsonObject stepToJson(const DeployStep &s)
{
    QJsonObject o;
    o.insert(QStringLiteral("id"), s.id);
    o.insert(QStringLiteral("name"), s.name);
    o.insert(QStringLiteral("type"), static_cast<int>(s.type));
    o.insert(QStringLiteral("enabled"), s.enabled);
    o.insert(QStringLiteral("sourcePath"), s.sourcePath);
    o.insert(QStringLiteral("targetPath"), s.targetPath);
    o.insert(QStringLiteral("dirCopyMode"), static_cast<int>(s.dirCopyMode));
    o.insert(QStringLiteral("errorPolicy"), static_cast<int>(s.errorPolicy));
    o.insert(QStringLiteral("overwrite"), s.overwrite);
    if (!s.runAsUser.trimmed().isEmpty())
        o.insert(QStringLiteral("runAsUser"), s.runAsUser.trimmed());
    if (!s.configRules.isEmpty()) {
        QJsonArray rArr;
        for (const ConfigModifyRule &r : s.configRules) {
            QJsonObject ro;
            ro.insert(QStringLiteral("enabled"), r.enabled);
            ro.insert(QStringLiteral("format"), static_cast<int>(r.format));
            ro.insert(QStringLiteral("action"), static_cast<int>(r.action));
            ro.insert(QStringLiteral("section"), r.section);
            ro.insert(QStringLiteral("key"), r.key);
            ro.insert(QStringLiteral("value"), r.value);
            ro.insert(QStringLiteral("note"), r.note);
            if (!r.comment.trimmed().isEmpty())
                ro.insert(QStringLiteral("comment"), r.comment);
            rArr.append(ro);
        }
        o.insert(QStringLiteral("configRules"), rArr);
    }
    if (!s.configEncoding.trimmed().isEmpty())
        o.insert(QStringLiteral("configEncoding"), s.configEncoding.trimmed());
    if (!s.dbProfileId.isEmpty())
        o.insert(QStringLiteral("dbProfileId"), s.dbProfileId);
    if (!s.sqlScripts.isEmpty()) {
        QJsonArray sArr;
        for (const SqlScriptItem &si : s.sqlScripts) {
            QJsonObject so;
            so.insert(QStringLiteral("enabled"), si.enabled);
            so.insert(QStringLiteral("path"), si.path);
            so.insert(QStringLiteral("encoding"), si.encoding);
            so.insert(QStringLiteral("note"), si.note);
            sArr.append(so);
        }
        o.insert(QStringLiteral("sqlScripts"), sArr);
    }
    if (s.type == StepType::ExecuteSql) {
        o.insert(QStringLiteral("sqlExpandVars"), s.sqlExpandVars);
        o.insert(QStringLiteral("sqlStopOnError"), s.sqlStopOnError);
        if (!s.sqlRollbackScript.isEmpty())
            o.insert(QStringLiteral("sqlRollbackScript"), s.sqlRollbackScript);
        if (!s.sqlVerifyQuery.isEmpty())
            o.insert(QStringLiteral("sqlVerifyQuery"), s.sqlVerifyQuery);
        if (!s.sqlVerifyExpected.isEmpty())
            o.insert(QStringLiteral("sqlVerifyExpected"), s.sqlVerifyExpected);
        if (!s.shellArgs.isEmpty())
            o.insert(QStringLiteral("shellArgs"), s.shellArgs);
    }
    o.insert(QStringLiteral("note"), s.note);
    if (!s.children.isEmpty()) {
        QJsonArray ch;
        for (const DeployStep &c : s.children)
            ch.append(stepToJson(c));
        o.insert(QStringLiteral("children"), ch);
    }
    return o;
}

DeployStep stepFromJson(const QJsonObject &o)
{
    DeployStep s;
    s.id = o.value(QStringLiteral("id")).toString();
    if (s.id.isEmpty())
        s.id = QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
    s.name = o.value(QStringLiteral("name")).toString();
    const int t = o.value(QStringLiteral("type")).toInt(0);
    s.type = (t >= 0 && t <= 7) ? static_cast<StepType>(t) : StepType::ExtractArchive;
    s.enabled = o.value(QStringLiteral("enabled")).toBool(true);
    s.sourcePath = o.value(QStringLiteral("sourcePath")).toString();
    s.targetPath = o.value(QStringLiteral("targetPath")).toString();
    const int m = o.value(QStringLiteral("dirCopyMode")).toInt(static_cast<int>(DirCopyMode::IncludeSelf));
    s.dirCopyMode = (m == 0) ? DirCopyMode::MergeContents : DirCopyMode::IncludeSelf;
    const int ep = o.value(QStringLiteral("errorPolicy")).toInt(static_cast<int>(StepErrorPolicy::StopOnError));
    s.errorPolicy = (ep == 1) ? StepErrorPolicy::SkipOnError : StepErrorPolicy::StopOnError;
    s.overwrite = o.value(QStringLiteral("overwrite")).toBool(true);
    s.runAsUser = o.value(QStringLiteral("runAsUser")).toString().trimmed();
    const QJsonArray rArr = o.value(QStringLiteral("configRules")).toArray();
    for (const QJsonValue &rv : rArr) {
        if (!rv.isObject())
            continue;
        const QJsonObject ro = rv.toObject();
        ConfigModifyRule r;
        r.enabled = ro.value(QStringLiteral("enabled")).toBool(true);
        const int fmt = ro.value(QStringLiteral("format")).toInt(0);
        r.format = (fmt >= 0 && fmt <= 6) ? static_cast<ConfigFileFormat>(fmt) : ConfigFileFormat::Ini;
        const int act = ro.value(QStringLiteral("action")).toInt(0);
        r.action = (act >= 0 && act <= 3) ? static_cast<ConfigModifyAction>(act) : ConfigModifyAction::SetOrAdd;
        r.section = ro.value(QStringLiteral("section")).toString();
        r.key = ro.value(QStringLiteral("key")).toString();
        r.value = ro.value(QStringLiteral("value")).toString();
        r.note = ro.value(QStringLiteral("note")).toString();
        r.comment = ro.value(QStringLiteral("comment")).toString();
        s.configRules.append(r);
    }
    s.configEncoding = o.value(QStringLiteral("configEncoding")).toString().trimmed();
    s.dbProfileId = o.value(QStringLiteral("dbProfileId")).toString();
    const QJsonArray sArr = o.value(QStringLiteral("sqlScripts")).toArray();
    for (const QJsonValue &sv : sArr) {
        if (!sv.isObject())
            continue;
        const QJsonObject so = sv.toObject();
        SqlScriptItem si;
        si.enabled = so.value(QStringLiteral("enabled")).toBool(true);
        si.path = so.value(QStringLiteral("path")).toString();
        si.encoding = so.value(QStringLiteral("encoding")).toString();
        si.note = so.value(QStringLiteral("note")).toString();
        if (!si.path.trimmed().isEmpty())
            s.sqlScripts.append(si);
    }
    s.sqlExpandVars = o.value(QStringLiteral("sqlExpandVars")).toBool(false);
    s.sqlStopOnError = o.value(QStringLiteral("sqlStopOnError")).toBool(true);
    s.sqlRollbackScript = o.value(QStringLiteral("sqlRollbackScript")).toString();
    s.sqlVerifyQuery = o.value(QStringLiteral("sqlVerifyQuery")).toString();
    s.sqlVerifyExpected = o.value(QStringLiteral("sqlVerifyExpected")).toString();
    s.shellArgs = o.value(QStringLiteral("shellArgs")).toString();
    s.note = o.value(QStringLiteral("note")).toString();
    const QJsonArray ch = o.value(QStringLiteral("children")).toArray();
    for (const QJsonValue &v : ch) {
        if (v.isObject())
            s.children.append(stepFromJson(v.toObject()));
    }
    return s;
}

QJsonObject planToJson(const DeployPlan &p)
{
    QJsonObject o;
    o.insert(QStringLiteral("id"), p.id);
    o.insert(QStringLiteral("name"), p.name);
    o.insert(QStringLiteral("description"), p.description);
    o.insert(QStringLiteral("stopOnError"), p.stopOnError);
    o.insert(QStringLiteral("autoBackup"), p.autoBackup);
    if (!p.variables.isEmpty()) {
        QJsonArray vArr;
        for (const PlanVariable &pv : p.variables) {
            QJsonObject vo;
            vo.insert(QStringLiteral("key"), pv.key);
            vo.insert(QStringLiteral("value"), pv.value);
            vo.insert(QStringLiteral("note"), pv.note);
            vArr.append(vo);
        }
        o.insert(QStringLiteral("variables"), vArr);
    }
    if (!p.dbProfiles.isEmpty()) {
        QJsonArray dArr;
        for (const DbConnectionProfile &dp : p.dbProfiles) {
            QJsonObject dpo;
            dpo.insert(QStringLiteral("id"), dp.id);
            dpo.insert(QStringLiteral("name"), dp.name);
            dpo.insert(QStringLiteral("engine"), static_cast<int>(dp.engine));
            dpo.insert(QStringLiteral("host"), dp.host);
            dpo.insert(QStringLiteral("port"), dp.port);
            dpo.insert(QStringLiteral("database"), dp.database);
            dpo.insert(QStringLiteral("username"), dp.username);
            // 安全约定：数据库密码绝不持久化写入 JSON
            if (!dp.clientPath.trimmed().isEmpty())
                dpo.insert(QStringLiteral("clientPath"), dp.clientPath.trimmed());
            dpo.insert(QStringLiteral("charset"), dp.charset);
            if (!dp.customCommandTemplate.trimmed().isEmpty())
                dpo.insert(QStringLiteral("customCommandTemplate"), dp.customCommandTemplate);
            dArr.append(dpo);
        }
        o.insert(QStringLiteral("dbProfiles"), dArr);
    }
    QJsonArray arr;
    for (const DeployStep &s : p.steps)
        arr.append(stepToJson(s));
    o.insert(QStringLiteral("steps"), arr);
    return o;
}

DeployPlan planFromJson(const QJsonObject &o)
{
    DeployPlan p;
    p.id = o.value(QStringLiteral("id")).toString();
    if (p.id.isEmpty())
        p.id = QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
    p.name = o.value(QStringLiteral("name")).toString(QStringLiteral("未命名方案"));
    p.description = o.value(QStringLiteral("description")).toString();
    p.stopOnError = o.value(QStringLiteral("stopOnError")).toBool(true);
    p.autoBackup = o.value(QStringLiteral("autoBackup")).toBool(true);
    const QJsonArray vArr = o.value(QStringLiteral("variables")).toArray();
    for (const QJsonValue &vv : vArr) {
        if (!vv.isObject())
            continue;
        const QJsonObject vo = vv.toObject();
        PlanVariable pv;
        pv.key = vo.value(QStringLiteral("key")).toString().trimmed();
        pv.value = vo.value(QStringLiteral("value")).toString();
        pv.note = vo.value(QStringLiteral("note")).toString();
        if (!pv.key.isEmpty())
            p.variables.append(pv);
    }
    const QJsonArray dArr = o.value(QStringLiteral("dbProfiles")).toArray();
    for (const QJsonValue &dv : dArr) {
        if (!dv.isObject())
            continue;
        const QJsonObject dpo = dv.toObject();
        DbConnectionProfile dp;
        dp.id = dpo.value(QStringLiteral("id")).toString();
        if (dp.id.isEmpty())
            dp.id = QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
        dp.name = dpo.value(QStringLiteral("name")).toString();
        const int eng = dpo.value(QStringLiteral("engine")).toInt(0);
        dp.engine = (eng >= 0 && eng <= 4) ? static_cast<DbEngineType>(eng) : DbEngineType::DamengDisql;
        dp.host = dpo.value(QStringLiteral("host")).toString(QStringLiteral("127.0.0.1"));
        dp.port = dpo.value(QStringLiteral("port")).toInt(5236);
        dp.database = dpo.value(QStringLiteral("database")).toString();
        dp.username = dpo.value(QStringLiteral("username")).toString();
        dp.clientPath = dpo.value(QStringLiteral("clientPath")).toString();
        dp.charset = dpo.value(QStringLiteral("charset")).toString(QStringLiteral("UTF-8"));
        dp.customCommandTemplate = dpo.value(QStringLiteral("customCommandTemplate")).toString();
        p.dbProfiles.append(dp);
    }
    const QJsonArray arr = o.value(QStringLiteral("steps")).toArray();
    for (const QJsonValue &v : arr) {
        if (v.isObject())
            p.steps.append(stepFromJson(v.toObject()));
    }
    return p;
}

QString plansFilePath(const QString &dataDir)
{
    return QDir(dataDir).filePath(QStringLiteral("deploy/plans.json"));
}

// 枚举某一步骤会写入的所有 (sourcePath, targetPath) 文件对。
struct TargetMapping
{
    QString sourcePath; // 空表示来自解压归档条目
    QString targetPath;
    bool fromArchive = false;
};

bool collectStepMappings(const DeployStep &step, const QString &lastExtractDir,
                         QVector<TargetMapping> *outMappings, QString *error)
{
    const QString src = resolveStepPath(step.sourcePath, lastExtractDir);
    const QString dst = resolveStepPath(step.targetPath, lastExtractDir);

    if (step.type == StepType::CreateDirectory) {
        TargetMapping m;
        m.sourcePath = QStringLiteral("(mkdir)");
        m.targetPath = normalizeCleanPath(dst);
        m.fromArchive = true; // 仅校验目标目录存在
        outMappings->append(m);
        return true;
    }

    if (step.type == StepType::ExtractArchive) {
        QStringList entries;
        if (!listArchiveEntries(src, &entries, error))
            return false;
        const QDir dstDir(dst);
        for (const QString &rel : entries) {
            TargetMapping m;
            m.sourcePath = QStringLiteral("%1::%2").arg(QFileInfo(src).fileName(), rel);
            m.targetPath = normalizeCleanPath(dstDir.filePath(rel));
            m.fromArchive = true;
            outMappings->append(m);
        }
        return true;
    }

    if (step.type == StepType::MoveDirectory) {
        const QFileInfo srcFi(src);
        const QString effectiveDstRoot = (step.dirCopyMode == DirCopyMode::IncludeSelf)
            ? QDir(dst).filePath(srcFi.fileName())
            : dst;
        // 若源目录仍在（未迁移），按源目录枚举；若已迁移完毕，按目标目录枚举并标为存在校验
        const bool srcStillExists = srcFi.exists() && srcFi.isDir();
        const QString scanRoot = srcStillExists ? src : effectiveDstRoot;
        if (!QFileInfo(scanRoot).exists() || !QFileInfo(scanRoot).isDir()) {
            if (error)
                *error = QStringLiteral("迁移源目录与目标目录均不存在：%1").arg(src);
            return false;
        }
        const QDir baseDir(scanRoot);
        const QDir dstRoot(effectiveDstRoot);
        QDirIterator it(scanRoot, QDir::Files | QDir::System | QDir::NoDotAndDotDot,
                        QDirIterator::Subdirectories);
        QStringList rels;
        while (it.hasNext()) {
            it.next();
            const QFileInfo fi = it.fileInfo();
            if (fi.isDir() && !fi.isSymLink())
                continue;
            rels.append(QDir::cleanPath(baseDir.relativeFilePath(fi.filePath())));
        }
        std::sort(rels.begin(), rels.end());
        for (const QString &rel : rels) {
            TargetMapping m;
            m.sourcePath = srcStillExists
                ? normalizeCleanPath(baseDir.filePath(rel))
                : QStringLiteral("(mv) %1").arg(rel);
            m.targetPath = normalizeCleanPath(dstRoot.filePath(rel));
            m.fromArchive = !srcStillExists;
            outMappings->append(m);
        }
        return true;
    }

    if (step.type == StepType::CopyDirectory) {
        const QFileInfo srcFi(src);
        if (!srcFi.exists() || !srcFi.isDir()) {
            if (error)
                *error = QStringLiteral("源目录不存在：%1").arg(src);
            return false;
        }
        const QDir srcRoot(src);
        const QString effectiveDstRoot = (step.dirCopyMode == DirCopyMode::IncludeSelf)
            ? QDir(dst).filePath(srcFi.fileName())
            : dst;
        const QDir dstRoot(effectiveDstRoot);

        QDirIterator it(src, QDir::Files | QDir::System | QDir::NoDotAndDotDot,
                        QDirIterator::Subdirectories);
        QStringList rels;
        while (it.hasNext()) {
            it.next();
            const QFileInfo fi = it.fileInfo();
            if (fi.isDir() && !fi.isSymLink())
                continue;
            rels.append(QDir::cleanPath(srcRoot.relativeFilePath(fi.filePath())));
        }
        std::sort(rels.begin(), rels.end());
        for (const QString &rel : rels) {
            TargetMapping m;
            m.sourcePath = normalizeCleanPath(srcRoot.filePath(rel));
            m.targetPath = normalizeCleanPath(dstRoot.filePath(rel));
            m.fromArchive = false;
            outMappings->append(m);
        }
        return true;
    }

    // CopyFile
    const QFileInfo srcFi(src);
    if (!srcFi.exists() && !srcFi.isSymLink()) {
        if (error)
            *error = QStringLiteral("源文件不存在：%1").arg(src);
        return false;
    }
    TargetMapping m;
    m.sourcePath = normalizeCleanPath(src);
    m.targetPath = normalizeCleanPath(resolveFileCopyTarget(src, dst));
    m.fromArchive = false;
    outMappings->append(m);
    return true;
}

} // namespace

int DeployStep::leafCount() const
{
    if (!isGroup())
        return 1;
    int total = 0;
    for (const DeployStep &c : children)
        total += c.leafCount();
    return total;
}

QString stepTypeName(StepType type)
{
    switch (type) {
    case StepType::ExtractArchive: return QStringLiteral("解压缩");
    case StepType::CopyDirectory: return QStringLiteral("目录拷贝");
    case StepType::CopyFile: return QStringLiteral("文件拷贝");
    case StepType::Group: return QStringLiteral("流程组");
    case StepType::MoveDirectory: return QStringLiteral("目录迁移");
    case StepType::CreateDirectory: return QStringLiteral("新建目录");
    case StepType::ModifyConfig: return QStringLiteral("配置修改");
    case StepType::ExecuteSql: return QStringLiteral("数据库/SQL");
    }
    return QStringLiteral("未知");
}

QString currentSystemUser()
{
#ifdef Q_OS_UNIX
    if (struct passwd *pw = ::getpwuid(::geteuid())) {
        if (pw->pw_name && pw->pw_name[0] != '\0')
            return QString::fromLocal8Bit(pw->pw_name);
    }
#endif
    const QString envUser = qEnvironmentVariable("USER");
    return envUser.isEmpty() ? QStringLiteral("nusp") : envUser;
}

bool isCurrentSystemUser(const QString &user)
{
    const QString u = user.trimmed();
    return u.isEmpty() || u == currentSystemUser();
}

QString fileOwnerName(const QString &path)
{
#ifdef Q_OS_UNIX
    struct stat st;
    const QByteArray b = QFile::encodeName(path);
    if (::stat(b.constData(), &st) == 0) {
        if (struct passwd *pw = ::getpwuid(st.st_uid)) {
            if (pw->pw_name && pw->pw_name[0] != '\0')
                return QString::fromLocal8Bit(pw->pw_name);
        }
        return QString::number(static_cast<qulonglong>(st.st_uid));
    }
#else
    Q_UNUSED(path);
#endif
    return {};
}

bool isFileWritableByCurrentUser(const QString &path)
{
    const QFileInfo fi(path);
    if (fi.exists())
        return fi.isWritable();
    const QFileInfo dirFi(fi.dir().absolutePath());
    return dirFi.exists() && dirFi.isWritable();
}

DeployStep cloneStepWithNewIds(const DeployStep &step, bool appendCopySuffix)
{
    DeployStep copy = step;
    copy.id = QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
    if (appendCopySuffix && !copy.name.isEmpty())
        copy.name += QStringLiteral(" (副本)");
    copy.children.clear();
    copy.children.reserve(step.children.size());
    for (const DeployStep &c : step.children)
        copy.children.append(cloneStepWithNewIds(c, false));
    return copy;
}

QString stepRunStateName(StepRunState state)
{
    switch (state) {
    case StepRunState::Pending: return QStringLiteral("待执行");
    case StepRunState::Running: return QStringLiteral("执行中");
    case StepRunState::Success: return QStringLiteral("成功");
    case StepRunState::Failed: return QStringLiteral("失败");
    case StepRunState::Skipped: return QStringLiteral("已跳过");
    case StepRunState::Canceled: return QStringLiteral("已取消");
    case StepRunState::RolledBack: return QStringLiteral("已回退");
    }
    return QStringLiteral("未知");
}

QString dirCopyModeName(DirCopyMode mode)
{
    switch (mode) {
    case DirCopyMode::MergeContents: return QStringLiteral("合并目录内容");
    case DirCopyMode::IncludeSelf: return QStringLiteral("连同源目录名");
    }
    return QStringLiteral("连同源目录名");
}

QString errorPolicyName(StepErrorPolicy policy)
{
    switch (policy) {
    case StepErrorPolicy::StopOnError: return QStringLiteral("遇错终止");
    case StepErrorPolicy::SkipOnError: return QStringLiteral("遇错跳过");
    }
    return QStringLiteral("遇错终止");
}

QString configFormatName(ConfigFileFormat fmt)
{
    switch (fmt) {
    case ConfigFileFormat::Ini: return QStringLiteral("INI / CONF");
    case ConfigFileFormat::KeyValue: return QStringLiteral("Key=Value");
    case ConfigFileFormat::TextReplace: return QStringLiteral("文本替换");
    case ConfigFileFormat::RegexReplace: return QStringLiteral("正则替换");
    case ConfigFileFormat::HostsMapping: return QStringLiteral("Hosts / TAB映射");
    case ConfigFileFormat::Xml: return QStringLiteral("XML 节点/属性");
    case ConfigFileFormat::BatchTemplate: return QStringLiteral("批量模板生成");
    }
    return QStringLiteral("INI / CONF");
}

QString configActionName(ConfigModifyAction action)
{
    switch (action) {
    case ConfigModifyAction::SetOrAdd: return QStringLiteral("修改/新增");
    case ConfigModifyAction::UpdateOnly: return QStringLiteral("仅修改已有");
    case ConfigModifyAction::DeleteKey: return QStringLiteral("删除项");
    case ConfigModifyAction::InsertComment: return QStringLiteral("插入注释行");
    }
    return QStringLiteral("修改/新增");
}

QString dbEngineName(DbEngineType engine)
{
    switch (engine) {
    case DbEngineType::DamengDisql: return QStringLiteral("达梦 DM8 (disql)");
    case DbEngineType::KingbaseKsql: return QStringLiteral("人大金仓 (ksql)");
    case DbEngineType::ShellDisql: return QStringLiteral("Shell 脚本 (含 disql)");
    case DbEngineType::Sqlite3: return QStringLiteral("SQLite3 (轻量/示例)");
    case DbEngineType::CustomCli: return QStringLiteral("自定义 CLI 模板");
    }
    return QStringLiteral("达梦 DM8 (disql)");
}

int naturalCompare(const QString &a, const QString &b)
{
    int ia = 0;
    int ib = 0;
    while (ia < a.size() && ib < b.size()) {
        if (a.at(ia).isDigit() && b.at(ib).isDigit()) {
            int ja = ia;
            while (ja < a.size() && a.at(ja).isDigit())
                ++ja;
            int jb = ib;
            while (jb < b.size() && b.at(jb).isDigit())
                ++jb;
            const QString numA = a.mid(ia, ja - ia);
            const QString numB = b.mid(ib, jb - ib);
            // 先按去前导零后的数值长度比较，再按字典序比较，避免大数字溢出
            int za = 0;
            while (za < numA.size() - 1 && numA.at(za) == QLatin1Char('0'))
                ++za;
            int zb = 0;
            while (zb < numB.size() - 1 && numB.at(zb) == QLatin1Char('0'))
                ++zb;
            const QString sigA = numA.mid(za);
            const QString sigB = numB.mid(zb);
            if (sigA.size() != sigB.size())
                return sigA.size() < sigB.size() ? -1 : 1;
            const int cmp = QString::compare(sigA, sigB);
            if (cmp != 0)
                return cmp;
            if (numA.size() != numB.size())
                return numA.size() < numB.size() ? -1 : 1;
            ia = ja;
            ib = jb;
        } else {
            const QChar ca = a.at(ia).toLower();
            const QChar cb = b.at(ib).toLower();
            if (ca != cb)
                return ca < cb ? -1 : 1;
            ++ia;
            ++ib;
        }
    }
    if (ia == a.size() && ib == b.size())
        return QString::compare(a, b);
    return ia == a.size() ? -1 : 1;
}

QStringList naturalSortStrings(QStringList list)
{
    std::sort(list.begin(), list.end(), [](const QString &x, const QString &y) {
        return naturalCompare(x, y) < 0;
    });
    return list;
}

QMap<QString, QStringList> collectPlanVariableUsage(const DeployPlan &plan)
{
    QMap<QString, QStringList> usage;
    const QRegularExpression varRe(QStringLiteral(R"(\$\{([A-Za-z0-9_]+)\})"));
    const QVector<FlattenedStep> flat = flattenPlanSteps(plan);
    auto record = [&](const QString &text, const QString &loc) {
        auto it = varRe.globalMatch(text);
        while (it.hasNext()) {
            const QString key = it.next().captured(1);
            if (key == QLatin1String("EXTRACT_DIR"))
                continue;
            QStringList &refs = usage[key];
            if (!refs.contains(loc))
                refs.append(loc);
        }
    };
    for (const FlattenedStep &fs : flat) {
        const DeployStep &s = fs.step;
        const QString baseLoc = QStringLiteral("#%1 %2").arg(fs.hierarchyNo, QFileInfo(s.targetPath).fileName().isEmpty() ? s.name : QFileInfo(s.targetPath).fileName());
        record(s.sourcePath, baseLoc);
        record(s.targetPath, baseLoc);
        for (const ConfigModifyRule &r : s.configRules) {
            if (!r.enabled)
                continue;
            record(r.section, baseLoc);
            record(r.key, baseLoc);
            record(r.value, baseLoc);
        }
        for (const SqlScriptItem &si : s.sqlScripts) {
            if (si.enabled)
                record(si.path, baseLoc);
        }
        record(s.sqlVerifyQuery, baseLoc);
        record(s.sqlVerifyExpected, baseLoc);
        record(s.shellArgs, baseLoc);
    }
    for (const DbConnectionProfile &dp : plan.dbProfiles) {
        const QString dpLoc = QStringLiteral("数据源[%1]").arg(dp.name);
        record(dp.host, dpLoc);
        record(dp.database, dpLoc);
        record(dp.username, dpLoc);
    }
    return usage;
}

QString detectDbClientPath(DbEngineType engine, const QString &configuredPath)
{
    const QString cfg = configuredPath.trimmed();
    if (!cfg.isEmpty())
        return cfg;

    auto firstExisting = [](const QStringList &candidates) -> QString {
        for (const QString &c : candidates) {
            if (!c.isEmpty() && QFileInfo::exists(c) && QFileInfo(c).isExecutable())
                return c;
        }
        return {};
    };

    if (engine == DbEngineType::DamengDisql) {
        const QString dmHome = qEnvironmentVariable("DM_HOME");
        QStringList cands;
        if (!dmHome.isEmpty())
            cands << QDir(dmHome).filePath(QStringLiteral("bin/disql"));
        cands << QStringLiteral("/opt/dmdbms/bin/disql")
              << QStringLiteral("/home/dmdba/dmdbms/bin/disql")
              << QStringLiteral("/usr/local/dmdbms/bin/disql")
              << QStandardPaths::findExecutable(QStringLiteral("disql"));
        const QString found = firstExisting(cands);
        return found.isEmpty() ? QStringLiteral("disql") : found;
    }
    if (engine == DbEngineType::KingbaseKsql) {
        const QString kbHome = qEnvironmentVariable("KINGBASE_HOME");
        QStringList cands;
        if (!kbHome.isEmpty())
            cands << QDir(kbHome).filePath(QStringLiteral("bin/ksql"));
        cands << QStringLiteral("/opt/Kingbase/ES/V8/Server/bin/ksql")
              << QStringLiteral("/home/kingbase/Kingbase/ES/V8/Server/bin/ksql")
              << QStandardPaths::findExecutable(QStringLiteral("ksql"));
        const QString found = firstExisting(cands);
        return found.isEmpty() ? QStringLiteral("ksql") : found;
    }
    if (engine == DbEngineType::ShellDisql) {
        const QString bash = QStandardPaths::findExecutable(QStringLiteral("bash"));
        return bash.isEmpty() ? QStringLiteral("/bin/sh") : bash;
    }
    if (engine == DbEngineType::Sqlite3) {
        const QString sq = QStandardPaths::findExecutable(QStringLiteral("sqlite3"));
        return sq.isEmpty() ? QStringLiteral("sqlite3") : sq;
    }
    return {};
}

QStringList scanSqlDirectory(const QString &dirPath, bool includeShell, bool recursive)
{
    QStringList found;
    const QFileInfo fi(dirPath);
    if (!fi.exists() || !fi.isDir())
        return found;

    const QDirIterator::IteratorFlags flags = recursive
        ? QDirIterator::Subdirectories
        : QDirIterator::NoIteratorFlags;
    QDirIterator it(dirPath, QDir::Files | QDir::Readable, flags);
    while (it.hasNext()) {
        it.next();
        const QString p = it.filePath();
        const QString low = p.toLower();
        if (low.endsWith(QStringLiteral(".sql"))
            || (includeShell && low.endsWith(QStringLiteral(".sh")))) {
            found.append(normalizeCleanPath(p));
        }
    }
    return naturalSortStrings(found);
}

QStringList scanSqlRiskWarnings(const QString &filePath)
{
    QStringList warns;
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly))
        return warns;
    const QByteArray raw = f.read(1024 * 1024); // 最多扫描前 1MB
    const QString text = QString::fromUtf8(raw);
    const QString upper = text.toUpper();

    if (upper.contains(QRegularExpression(QStringLiteral(R"(\bDROP\s+DATABASE\b)"))))
        warns.append(QStringLiteral("含 DROP DATABASE 高危删库语句"));
    if (upper.contains(QRegularExpression(QStringLiteral(R"(\bDROP\s+SCHEMA\b)"))))
        warns.append(QStringLiteral("含 DROP SCHEMA 高危删模式语句"));
    if (upper.contains(QRegularExpression(QStringLiteral(R"(\bDROP\s+TABLE\b)"))))
        warns.append(QStringLiteral("含 DROP TABLE 删表语句"));
    if (upper.contains(QRegularExpression(QStringLiteral(R"(\bTRUNCATE\s+TABLE\b)"))))
        warns.append(QStringLiteral("含 TRUNCATE TABLE 清表语句"));

    // 检查无 WHERE 条件的 DELETE / UPDATE 语句
    const QStringList stmts = upper.split(QLatin1Char(';'), Qt::SkipEmptyParts);
    for (const QString &st : stmts) {
        const QString t = st.trimmed();
        if (t.contains(QRegularExpression(QStringLiteral(R"(\bDELETE\s+FROM\b)")))
            && !t.contains(QRegularExpression(QStringLiteral(R"(\bWHERE\b)")))) {
            if (!warns.contains(QStringLiteral("含无 WHERE 条件的 DELETE 全表删除语句")))
                warns.append(QStringLiteral("含无 WHERE 条件的 DELETE 全表删除语句"));
        }
        if (t.contains(QRegularExpression(QStringLiteral(R"(\bUPDATE\s+\S+\s+SET\b)")))
            && !t.contains(QRegularExpression(QStringLiteral(R"(\bWHERE\b)")))) {
            if (!warns.contains(QStringLiteral("含无 WHERE 条件的 UPDATE 全表更新语句")))
                warns.append(QStringLiteral("含无 WHERE 条件的 UPDATE 全表更新语句"));
        }
    }
    return warns;
}

bool hasDamengDisqlError(const QString &output)
{
    static const QRegularExpression dmErrCode(QStringLiteral(R"(\[-\d{3,6}\]\s*:)"));
    if (dmErrCode.match(output).hasMatch())
        return true;
    if (output.contains(QStringLiteral("附近出现错误"))
        || output.contains(QStringLiteral("登录失败"))
        || output.contains(QStringLiteral("服务器连接失败"))
        || output.contains(QStringLiteral("网络通信异常"))
        || output.contains(QStringLiteral("Invalid username or password"), Qt::CaseInsensitive)) {
        return true;
    }
    return false;
}

namespace {

bool runProcessWithEnvAndStdin(const QString &program,
                               const QStringList &args,
                               const QProcessEnvironment &env,
                               const QByteArray &stdinBytes,
                               const std::function<bool()> &isCanceled,
                               QByteArray *stdOut,
                               QByteArray *stdErr,
                               int *exitCodeOut,
                               bool *wasCanceled,
                               QString *error)
{
    QProcess proc;
    proc.setProcessEnvironment(env);
    proc.start(program, args);
    if (!proc.waitForStarted(5000)) {
        if (error)
            *error = QStringLiteral("无法启动命令 %1：%2").arg(program, proc.errorString());
        return false;
    }
    if (!stdinBytes.isEmpty()) {
        proc.write(stdinBytes);
        proc.waitForBytesWritten(3000);
    }
    proc.closeWriteChannel();

    QByteArray outBuf;
    QByteArray errBuf;
    auto drain = [&]() {
        const QByteArray co = proc.readAllStandardOutput();
        if (!co.isEmpty())
            outBuf.append(co);
        const QByteArray ce = proc.readAllStandardError();
        if (!ce.isEmpty())
            errBuf.append(ce);
    };

    while (proc.state() != QProcess::NotRunning) {
        proc.waitForReadyRead(80);
        drain();
        if (isCanceled && isCanceled()) {
            proc.terminate();
            if (!proc.waitForFinished(1000))
                proc.kill();
            proc.waitForFinished(500);
            drain();
            if (wasCanceled)
                *wasCanceled = true;
            if (error)
                *error = QStringLiteral("已取消执行命令 %1").arg(program);
            return false;
        }
        if (proc.state() != QProcess::NotRunning && proc.waitForFinished(40))
            break;
    }
    drain();

    if (stdOut)
        *stdOut = outBuf;
    if (stdErr)
        *stdErr = errBuf;
    if (exitCodeOut)
        *exitCodeOut = proc.exitCode();

    if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
        if (error) {
            const QString combined = QString::fromLocal8Bit(errBuf.isEmpty() ? outBuf : errBuf).trimmed();
            *error = QStringLiteral("命令 %1 执行失败（退出码 %2）%3")
                         .arg(program)
                         .arg(proc.exitCode())
                         .arg(combined.isEmpty() ? QString() : QStringLiteral("：%1").arg(combined.left(400)));
        }
        return false;
    }
    return true;
}

QProcessEnvironment buildDbProcessEnv(const DbConnectionProfile &profile,
                                      const QString &clientPath,
                                      const QVector<PlanVariable> &planVars)
{
    QProcessEnvironment env = tw::cleanHostProcessEnvironment();
    const QString host = expandPlanVariables(profile.host, QString(), planVars);
    const QString db = expandPlanVariables(profile.database, QString(), planVars);
    const QString user = expandPlanVariables(profile.username, QString(), planVars);

    env.insert(QStringLiteral("DB_HOST"), host);
    env.insert(QStringLiteral("DB_PORT"), QString::number(profile.port));
    env.insert(QStringLiteral("DB_NAME"), db);
    env.insert(QStringLiteral("DB_USER"), user);
    env.insert(QStringLiteral("DB_PWD"), profile.password);
    env.insert(QStringLiteral("DB_PASSWORD"), profile.password);
    env.insert(QStringLiteral("DB_CHARSET"), profile.charset);

    // 自动补充达梦 DM_HOME / LD_LIBRARY_PATH / DISQL_BIN，保障 disql 与调用 disql 的 shell 脚本零障碍运行
    const QString disqlBin = detectDbClientPath(DbEngineType::DamengDisql,
                                                profile.engine == DbEngineType::DamengDisql ? clientPath : QString());
    if (QFileInfo::exists(disqlBin)) {
        env.insert(QStringLiteral("DISQL_BIN"), disqlBin);
        const QDir binDir = QFileInfo(disqlBin).dir();
        QDir dmHomeDir = binDir;
        if (binDir.dirName() == QLatin1String("bin"))
            dmHomeDir.cdUp();
        if (!env.contains(QStringLiteral("DM_HOME")))
            env.insert(QStringLiteral("DM_HOME"), dmHomeDir.absolutePath());
        const QString oldPath = env.value(QStringLiteral("PATH"));
        if (!oldPath.contains(binDir.absolutePath()))
            env.insert(QStringLiteral("PATH"), binDir.absolutePath() + QLatin1Char(':') + oldPath);
        const QString oldLd = env.value(QStringLiteral("LD_LIBRARY_PATH"));
        if (!oldLd.contains(binDir.absolutePath()))
            env.insert(QStringLiteral("LD_LIBRARY_PATH"),
                       oldLd.isEmpty() ? binDir.absolutePath() : (binDir.absolutePath() + QLatin1Char(':') + oldLd));
    }

    if (profile.engine == DbEngineType::KingbaseKsql && !profile.password.isEmpty())
        env.insert(QStringLiteral("PGPASSWORD"), profile.password);

    // 注入全部方案级环境变量，供 Shell 脚本直接使用 $NODE_HOST / $APP_PORT 等
    for (const PlanVariable &pv : planVars) {
        if (!pv.key.trimmed().isEmpty())
            env.insert(pv.key.trimmed(), pv.value);
    }
    return env;
}

QString formatDamengConnLine(const DbConnectionProfile &profile, const QVector<PlanVariable> &planVars)
{
    const QString user = expandPlanVariables(profile.username, QString(), planVars);
    const QString host = expandPlanVariables(profile.host, QString(), planVars);
    QString pwd = profile.password;
    pwd.replace(QLatin1Char('"'), QStringLiteral("\\\""));
    return QStringLiteral("CONN %1/\"%2\"@%3:%4").arg(user, pwd, host).arg(profile.port);
}

bool readScriptTextAutoEncoding(const QString &filePath, const QString &preferredEnc, QString *outText, QString *outError)
{
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) {
        if (outError)
            *outError = QStringLiteral("无法读取脚本文件：%1").arg(filePath);
        return false;
    }
    QByteArray raw = f.readAll();
    f.close();
    if (raw.startsWith("\xEF\xBB\xBF"))
        raw.remove(0, 3);

    QString enc = preferredEnc.trimmed().toUpper();
    if (enc == QLatin1String("GBK") || enc == QLatin1String("GB18030")) {
        if (QTextCodec *codec = QTextCodec::codecForName("GB18030")) {
            *outText = codec->toUnicode(raw);
            return true;
        }
    }
    // 自动探测：先尝试 UTF-8 严格解码，若含非法多字节序列则回退 GB18030
    QTextCodec::ConverterState st;
    QTextCodec *utf8 = QTextCodec::codecForName("UTF-8");
    const QString decoded = utf8 ? utf8->toUnicode(raw.constData(), raw.size(), &st) : QString::fromUtf8(raw);
    if (st.invalidChars > 0) {
        if (QTextCodec *gb = QTextCodec::codecForName("GB18030")) {
            *outText = gb->toUnicode(raw);
            return true;
        }
    }
    *outText = decoded;
    return true;
}

bool executeSingleDbScript(const DbConnectionProfile &profile,
                           const QString &scriptPath,
                           const QString &scriptEncoding,
                           bool expandVars,
                           bool stopOnError,
                           const QString &shellArgs,
                           const QString &runAsUser,
                           const QString &runAsPwd,
                           const QString &lastExtractDir,
                           const QVector<PlanVariable> &planVars,
                           const std::function<bool()> &isCanceled,
                           QString *outText,
                           bool *wasCanceled,
                           QString *outError)
{
    if (!QFileInfo::exists(scriptPath)) {
        if (outError)
            *outError = QStringLiteral("脚本文件不存在：%1").arg(scriptPath);
        return false;
    }

    const QString client = detectDbClientPath(profile.engine, profile.clientPath);
    const QProcessEnvironment env = buildDbProcessEnv(profile, client, planVars);

    // 若脚本为 .sh 或数据源类型为 ShellDisql，则按 Shell 脚本模式执行（支持内部调用 disql 及全部环境变量）
    const bool isShellMode = (profile.engine == DbEngineType::ShellDisql)
        || scriptPath.toLower().endsWith(QStringLiteral(".sh"));

    if (isShellMode) {
        const QString expandedArgs = expandPlanVariables(shellArgs.trimmed(), lastExtractDir, planVars);
        if (!isCurrentSystemUser(runAsUser)) {
            QString envPrefix;
            envPrefix += QStringLiteral("export DB_HOST=%1 DB_PORT=%2 DB_NAME=%3 DB_USER=%4 DB_PWD=%5; ")
                             .arg(shellQuote(env.value(QStringLiteral("DB_HOST"))),
                                  shellQuote(env.value(QStringLiteral("DB_PORT"))),
                                  shellQuote(env.value(QStringLiteral("DB_NAME"))),
                                  shellQuote(env.value(QStringLiteral("DB_USER"))),
                                  shellQuote(profile.password));
            if (env.contains(QStringLiteral("DM_HOME")))
                envPrefix += QStringLiteral("export DM_HOME=%1 PATH=%2:$PATH LD_LIBRARY_PATH=%2:${LD_LIBRARY_PATH:-}; ")
                                 .arg(shellQuote(env.value(QStringLiteral("DM_HOME"))),
                                      shellQuote(QDir(env.value(QStringLiteral("DM_HOME"))).filePath(QStringLiteral("bin"))));
            for (const PlanVariable &pv : planVars) {
                const QString k = pv.key.trimmed();
                if (isSafeShellIdentifier(k))
                    envPrefix += QStringLiteral("export %1=%2; ").arg(k, shellQuote(pv.value));
            }
            const QString cmd = QStringLiteral("%1bash %2 %3").arg(envPrefix, shellQuote(scriptPath), expandedArgs);
            QByteArray so, se;
            const bool ok = runShellAsUser(runAsUser, runAsPwd, cmd, isCanceled, &so, &se, wasCanceled, outError);
            const QString combined = QString::fromLocal8Bit(so + se).trimmed();
            if (outText)
                *outText = combined;
            if (ok && hasDamengDisqlError(combined)) {
                if (outError)
                    *outError = QStringLiteral("Shell 脚本内达梦 disql 报错：%1").arg(combined.left(400));
                return false;
            }
            return ok;
        }

        QStringList args;
        args << scriptPath;
        if (!expandedArgs.isEmpty())
            args << QProcess::splitCommand(expandedArgs);
        QByteArray so, se;
        int code = 0;
        const bool ok = runProcessWithEnvAndStdin(client, args, env, QByteArray(), isCanceled, &so, &se, &code, wasCanceled, outError);
        const QString combined = QString::fromLocal8Bit(so + se).trimmed();
        if (outText)
            *outText = combined;
        if (ok && hasDamengDisqlError(combined)) {
            if (outError)
                *outError = QStringLiteral("Shell 脚本内达梦 disql 报错：%1").arg(combined.left(400));
            return false;
        }
        return ok;
    }

    // 准备实际执行的 SQL 文本（处理编码自动识别 + 可选 ${VAR} 变量替换）
    QString sqlText;
    if (!readScriptTextAutoEncoding(scriptPath, scriptEncoding, &sqlText, outError))
        return false;
    if (expandVars)
        sqlText = expandPlanVariables(sqlText, lastExtractDir, planVars);

    QTemporaryFile tmpSql(QDir::tempPath() + QStringLiteral("/tw_sql_XXXXXX.sql"));
    QString effectiveScriptPath = scriptPath;
    if (expandVars || !scriptEncoding.trimmed().isEmpty()) {
        if (!tmpSql.open()) {
            if (outError)
                *outError = QStringLiteral("无法创建临时 SQL 文件");
            return false;
        }
        tmpSql.write(sqlText.toUtf8());
        tmpSql.flush();
        effectiveScriptPath = tmpSql.fileName();
    }

    QByteArray so, se;
    int code = 0;
    if (profile.engine == DbEngineType::DamengDisql) {
        QString stdinStr;
        stdinStr += QStringLiteral("SET ECHO OFF;\nSET FEEDBACK OFF;\n");
        if (stopOnError)
            stdinStr += QStringLiteral("WHENEVER SQLERROR EXIT SQL.SQLCODE;\n");
        stdinStr += formatDamengConnLine(profile, planVars) + QLatin1Char('\n');
        stdinStr += QStringLiteral("SET ECHO ON;\nSET FEEDBACK ON;\n");
        stdinStr += QStringLiteral("START %1\nEXIT;\n").arg(effectiveScriptPath);

        const bool ok = runProcessWithEnvAndStdin(client, {QStringLiteral("/nolog")}, env, stdinStr.toUtf8(),
                                                  isCanceled, &so, &se, &code, wasCanceled, outError);
        const QString combined = QString::fromLocal8Bit(so + se).trimmed();
        if (outText)
            *outText = combined;
        if (!ok)
            return false;
        if (hasDamengDisqlError(combined)) {
            if (outError)
                *outError = QStringLiteral("达梦 disql 返回错误：%1").arg(combined.left(400));
            return false;
        }
        return true;
    }

    if (profile.engine == DbEngineType::KingbaseKsql) {
        const QString host = expandPlanVariables(profile.host, lastExtractDir, planVars);
        const QString db = expandPlanVariables(profile.database, lastExtractDir, planVars);
        const QString user = expandPlanVariables(profile.username, lastExtractDir, planVars);
        QStringList args;
        args << QStringLiteral("-h") << host
             << QStringLiteral("-p") << QString::number(profile.port)
             << QStringLiteral("-U") << user
             << QStringLiteral("-d") << db;
        if (stopOnError)
            args << QStringLiteral("-v") << QStringLiteral("ON_ERROR_STOP=1");
        args << QStringLiteral("-f") << effectiveScriptPath;
        const bool ok = runProcessWithEnvAndStdin(client, args, env, QByteArray(),
                                                  isCanceled, &so, &se, &code, wasCanceled, outError);
        if (outText)
            *outText = QString::fromLocal8Bit(so + se).trimmed();
        return ok;
    }

    if (profile.engine == DbEngineType::Sqlite3) {
        const QString dbPath = resolveStepPath(profile.database, lastExtractDir, planVars);
        if (dbPath.isEmpty()) {
            if (outError)
                *outError = QStringLiteral("SQLite3 数据库文件路径不能为空");
            return false;
        }
        const QFileInfo dbFi(dbPath);
        if (!dbFi.dir().exists())
            dbFi.dir().mkpath(QStringLiteral("."));
        QStringList args;
        if (stopOnError)
            args << QStringLiteral("-bail");
        args << dbPath;
        const bool ok = runProcessWithEnvAndStdin(client, args, env, sqlText.toUtf8(),
                                                  isCanceled, &so, &se, &code, wasCanceled, outError);
        if (outText)
            *outText = QString::fromLocal8Bit(so + se).trimmed();
        return ok;
    }

    // CustomCli
    QString tmpl = profile.customCommandTemplate.trimmed();
    if (tmpl.isEmpty()) {
        if (outError)
            *outError = QStringLiteral("自定义 CLI 命令模板不能为空");
        return false;
    }
    tmpl.replace(QStringLiteral("{host}"), shellQuote(expandPlanVariables(profile.host, lastExtractDir, planVars)));
    tmpl.replace(QStringLiteral("{port}"), QString::number(profile.port));
    tmpl.replace(QStringLiteral("{database}"), shellQuote(expandPlanVariables(profile.database, lastExtractDir, planVars)));
    tmpl.replace(QStringLiteral("{user}"), shellQuote(expandPlanVariables(profile.username, lastExtractDir, planVars)));
    // 密码统一通过环境变量 $DB_PASSWORD 传入，绝不拼入 /bin/sh -c 命令行参数（避免 ps -ef 暴露明文）
    tmpl.replace(QStringLiteral("'{password}'"), QStringLiteral("\"$DB_PASSWORD\""));
    tmpl.replace(QStringLiteral("\"{password}\""), QStringLiteral("\"$DB_PASSWORD\""));
    tmpl.replace(QStringLiteral("{password}"), QStringLiteral("\"$DB_PASSWORD\""));
    tmpl.replace(QStringLiteral("{script}"), shellQuote(effectiveScriptPath));
    const bool ok = runProcessWithEnvAndStdin(QStringLiteral("/bin/sh"), {QStringLiteral("-c"), tmpl}, env,
                                              QByteArray(), isCanceled, &so, &se, &code, wasCanceled, outError);
    if (outError && !outError->isEmpty())
        *outError = redactSecret(*outError, profile.password);
    if (outText)
        *outText = redactSecret(QString::fromLocal8Bit(so + se).trimmed(), profile.password);
    return ok;
}

} // namespace

bool testDbConnection(const DbConnectionProfile &profile,
                      const QVector<PlanVariable> &planVars,
                      QString *messageOut)
{
    const QString client = detectDbClientPath(profile.engine, profile.clientPath);
    const QProcessEnvironment env = buildDbProcessEnv(profile, client, planVars);
    QByteArray so, se;
    int code = 0;
    bool canceled = false;
    QString err;

    if (profile.engine == DbEngineType::ShellDisql) {
        const QString disql = detectDbClientPath(DbEngineType::DamengDisql, profile.clientPath);
        if (messageOut) {
            *messageOut = QStringLiteral("Shell 解释器：%1；探测到达梦 disql：%2")
                              .arg(client, QFileInfo::exists(disql) ? disql : QStringLiteral("未检测到（将依赖脚本内 PATH/DM_HOME）"));
        }
        return QFileInfo::exists(client) || !QStandardPaths::findExecutable(client).isEmpty();
    }
    if (profile.engine == DbEngineType::Sqlite3) {
        const QString dbPath = resolveStepPath(profile.database, QString(), planVars);
        const bool ok = runProcessWithEnvAndStdin(client, {dbPath, QStringLiteral("SELECT 1;")}, env,
                                                  QByteArray(), {}, &so, &se, &code, &canceled, &err);
        if (messageOut)
            *messageOut = ok ? QStringLiteral("SQLite3 连通正常（%1）").arg(dbPath) : err;
        return ok;
    }
    if (profile.engine == DbEngineType::DamengDisql) {
        const QString stdinStr = QStringLiteral("SET ECHO OFF;\nWHENEVER SQLERROR EXIT SQL.SQLCODE;\n%1\nSELECT 1 FROM DUAL;\nEXIT;\n")
                                     .arg(formatDamengConnLine(profile, planVars));
        const bool ok = runProcessWithEnvAndStdin(client, {QStringLiteral("/nolog")}, env, stdinStr.toUtf8(),
                                                  {}, &so, &se, &code, &canceled, &err);
        const QString combined = QString::fromLocal8Bit(so + se).trimmed();
        if (!ok || hasDamengDisqlError(combined)) {
            if (messageOut)
                *messageOut = err.isEmpty() ? combined.left(300) : err;
            return false;
        }
        if (messageOut)
            *messageOut = QStringLiteral("达梦 DM8 (disql) 连接测试成功：%1:%2").arg(profile.host).arg(profile.port);
        return true;
    }
    if (profile.engine == DbEngineType::KingbaseKsql) {
        const QString host = expandPlanVariables(profile.host, QString(), planVars);
        const QString db = expandPlanVariables(profile.database, QString(), planVars);
        const QString user = expandPlanVariables(profile.username, QString(), planVars);
        const bool ok = runProcessWithEnvAndStdin(
            client,
            {QStringLiteral("-h"), host, QStringLiteral("-p"), QString::number(profile.port),
             QStringLiteral("-U"), user, QStringLiteral("-d"), db, QStringLiteral("-c"), QStringLiteral("SELECT 1;")},
            env, QByteArray(), {}, &so, &se, &code, &canceled, &err);
        if (messageOut)
            *messageOut = ok ? QStringLiteral("人大金仓 (ksql) 连接测试成功：%1:%2/%3").arg(host).arg(profile.port).arg(db) : err;
        return ok;
    }
    if (messageOut)
        *messageOut = QStringLiteral("自定义 CLI 模板已保存，将在执行时按模板调用");
    return !profile.customCommandTemplate.trimmed().isEmpty();
}

bool executeSqlQueryForVerify(const DbConnectionProfile &profile,
                              const QString &query,
                              const QVector<PlanVariable> &planVars,
                              QString *outValue,
                              QString *outError)
{
    const QString expandedQuery = expandPlanVariables(query.trimmed(), QString(), planVars);
    if (expandedQuery.isEmpty()) {
        if (outError)
            *outError = QStringLiteral("校验 SQL 不能为空");
        return false;
    }
    const QString client = detectDbClientPath(profile.engine, profile.clientPath);
    const QProcessEnvironment env = buildDbProcessEnv(profile, client, planVars);
    QByteArray so, se;
    int code = 0;
    bool canceled = false;

    if (profile.engine == DbEngineType::Sqlite3) {
        const QString dbPath = resolveStepPath(profile.database, QString(), planVars);
        if (!runProcessWithEnvAndStdin(client, {dbPath, expandedQuery}, env, QByteArray(), {}, &so, &se, &code, &canceled, outError))
            return false;
        if (outValue)
            *outValue = QString::fromLocal8Bit(so).trimmed();
        return true;
    }
    if (profile.engine == DbEngineType::DamengDisql) {
        const QString stdinStr = QStringLiteral("SET ECHO OFF;\nSET HEADING OFF;\nSET FEEDBACK OFF;\nWHENEVER SQLERROR EXIT SQL.SQLCODE;\n%1\n%2%3\nEXIT;\n")
                                     .arg(formatDamengConnLine(profile, planVars),
                                          expandedQuery,
                                          expandedQuery.endsWith(QLatin1Char(';')) ? QString() : QStringLiteral(";"));
        if (!runProcessWithEnvAndStdin(client, {QStringLiteral("/nolog")}, env, stdinStr.toUtf8(), {}, &so, &se, &code, &canceled, outError))
            return false;
        const QString combined = QString::fromLocal8Bit(so + se).trimmed();
        if (hasDamengDisqlError(combined)) {
            if (outError)
                *outError = combined.left(300);
            return false;
        }
        // 提取最后一行非空结果
        const QStringList lines = QString::fromLocal8Bit(so).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        QString val;
        for (int i = lines.size() - 1; i >= 0; --i) {
            const QString t = lines.at(i).trimmed();
            if (!t.isEmpty() && !t.startsWith(QStringLiteral("SQL>")) && !t.contains(QStringLiteral("服务器"))) {
                val = t;
                break;
            }
        }
        if (outValue)
            *outValue = val.isEmpty() ? combined : val;
        return true;
    }
    if (profile.engine == DbEngineType::KingbaseKsql) {
        const QString host = expandPlanVariables(profile.host, QString(), planVars);
        const QString db = expandPlanVariables(profile.database, QString(), planVars);
        const QString user = expandPlanVariables(profile.username, QString(), planVars);
        if (!runProcessWithEnvAndStdin(
                client,
                {QStringLiteral("-h"), host, QStringLiteral("-p"), QString::number(profile.port),
                 QStringLiteral("-U"), user, QStringLiteral("-d"), db, QStringLiteral("-t"), QStringLiteral("-A"),
                 QStringLiteral("-c"), expandedQuery},
                env, QByteArray(), {}, &so, &se, &code, &canceled, outError)) {
            return false;
        }
        if (outValue)
            *outValue = QString::fromLocal8Bit(so).trimmed();
        return true;
    }
    if (outError)
        *outError = QStringLiteral("当前数据源类型不支持直接执行 SQL 校验查询");
    return false;
}

QString verifyStatusName(VerifyItemStatus status)
{
    switch (status) {
    case VerifyItemStatus::Pass: return QStringLiteral("通过");
    case VerifyItemStatus::Mismatch: return QStringLiteral("MD5不一致");
    case VerifyItemStatus::Missing: return QStringLiteral("目标缺失");
    case VerifyItemStatus::Overridden: return QStringLiteral("已被覆盖");
    case VerifyItemStatus::Error: return QStringLiteral("校验错误");
    }
    return QStringLiteral("未知");
}

namespace {

void flattenRecursive(const QVector<DeployStep> &nodes,
                      const QString &prefixNo,
                      const QString &groupPath,
                      const QString &topGroup,
                      bool parentEnabled,
                      QVector<FlattenedStep> &out)
{
    for (int i = 0; i < nodes.size(); ++i) {
        const DeployStep &s = nodes.at(i);
        const QString myNo = prefixNo.isEmpty()
            ? QString::number(i + 1)
            : QStringLiteral("%1.%2").arg(prefixNo).arg(i + 1);
        const bool effEnabled = parentEnabled && s.enabled;
        if (s.isGroup()) {
            const QString nextGroupPath = groupPath.isEmpty()
                ? s.name
                : QStringLiteral("%1 / %2").arg(groupPath, s.name);
            const QString nextTop = topGroup.isEmpty() ? s.name : topGroup;
            flattenRecursive(s.children, myNo, nextGroupPath, nextTop, effEnabled, out);
        } else {
            FlattenedStep fs;
            fs.flatIndex = out.size();
            fs.hierarchyNo = myNo;
            fs.groupPath = groupPath;
            fs.topGroupName = topGroup;
            fs.step = s;
            fs.effectiveEnabled = effEnabled;
            out.append(fs);
        }
    }
}

} // namespace

QVector<FlattenedStep> flattenPlanSteps(const DeployPlan &plan)
{
    QVector<FlattenedStep> out;
    flattenRecursive(plan.steps, QString(), QString(), QString(), true, out);
    return out;
}

int countPlanLeafSteps(const DeployPlan &plan)
{
    int total = 0;
    for (const DeployStep &s : plan.steps)
        total += s.leafCount();
    return total;
}

QString expandPlanVariables(const QString &rawText, const QString &lastExtractDir,
                            const QVector<PlanVariable> &planVars)
{
    QString out = rawText;
    if (!lastExtractDir.isEmpty())
        out.replace(QStringLiteral("${EXTRACT_DIR}"), lastExtractDir);
    for (const PlanVariable &pv : planVars) {
        if (!pv.key.trimmed().isEmpty())
            out.replace(QStringLiteral("${%1}").arg(pv.key.trimmed()), pv.value);
    }
    return out;
}

QString resolveStepPath(const QString &rawPath, const QString &lastExtractDir,
                        const QVector<PlanVariable> &planVars)
{
    QString out = expandPlanVariables(rawPath.trimmed(), lastExtractDir, planVars);
    const bool hadTrailingSlash = out.size() > 1 && out.endsWith(QLatin1Char('/'));
    out = normalizeCleanPath(out);
    if (hadTrailingSlash && !out.endsWith(QLatin1Char('/')))
        out.append(QLatin1Char('/'));
    return out;
}

QString findExtractDirBeforeStep(const DeployPlan &plan, int flatStepIndex)
{
    const QVector<FlattenedStep> flat = flattenPlanSteps(plan);
    QString lastExtract;
    const int limit = qMin(flatStepIndex, flat.size());
    for (int i = 0; i < limit; ++i) {
        const FlattenedStep &fs = flat.at(i);
        if (fs.effectiveEnabled && fs.step.type == StepType::ExtractArchive
            && !fs.step.targetPath.trimmed().isEmpty()) {
            lastExtract = resolveStepPath(fs.step.targetPath, lastExtract, plan.variables);
        }
    }
    return lastExtract;
}

namespace {

bool parseIniSectionHeader(const QString &trimmedLine, QString *outSec)
{
    if (!trimmedLine.startsWith(QLatin1Char('[')))
        return false;
    const int closeIdx = trimmedLine.indexOf(QLatin1Char(']'));
    if (closeIdx <= 1)
        return false;
    if (outSec)
        *outSec = trimmedLine.mid(1, closeIdx - 1).trimmed();
    return true;
}

bool parseKeyValueLine(const QString &line, QString *outKey, QString *outVal,
                       QString *outPrefix, QString *outSuffixComment)
{
    const QString trimmed = line.trimmed();
    if (trimmed.isEmpty() || trimmed.startsWith(QLatin1Char('#')) || trimmed.startsWith(QLatin1Char(';')))
        return false;
    const int eqIdx = line.indexOf(QLatin1Char('='));
    if (eqIdx <= 0)
        return false;
    const QString rawKey = line.left(eqIdx).trimmed();
    if (rawKey.isEmpty() || rawKey.startsWith(QLatin1Char('[')))
        return false;

    // 保留原行 "=" 两侧空格风格
    int afterEq = eqIdx + 1;
    while (afterEq < line.size() && (line.at(afterEq) == QLatin1Char(' ') || line.at(afterEq) == QLatin1Char('\t')))
        ++afterEq;

    QString rhs = line.mid(afterEq);
    QString inlineComment;
    // 简单识别行尾注释（以 " #" 或 " ;" 引导）
    const int hashPos = rhs.indexOf(QStringLiteral(" #"));
    const int semiPos = rhs.indexOf(QStringLiteral(" ;"));
    int cPos = -1;
    if (hashPos >= 0 && semiPos >= 0)
        cPos = qMin(hashPos, semiPos);
    else if (hashPos >= 0)
        cPos = hashPos;
    else if (semiPos >= 0)
        cPos = semiPos;

    if (cPos >= 0) {
        inlineComment = rhs.mid(cPos);
        rhs = rhs.left(cPos).trimmed();
    } else {
        rhs = rhs.trimmed();
    }

    if (outKey)
        *outKey = rawKey;
    if (outVal)
        *outVal = rhs;
    if (outPrefix)
        *outPrefix = line.left(afterEq);
    if (outSuffixComment)
        *outSuffixComment = inlineComment;
    return true;
}

bool readIniOrKvValue(const QString &text, ConfigFileFormat fmt, const QString &targetSec,
                      const QString &targetKey, QString *outVal)
{
    const QStringList lines = text.split(QLatin1Char('\n'));
    QString curSec;
    for (QString line : lines) {
        if (line.endsWith(QLatin1Char('\r')))
            line.chop(1);
        const QString trimmed = line.trimmed();
        QString sec;
        if (fmt == ConfigFileFormat::Ini && parseIniSectionHeader(trimmed, &sec)) {
            curSec = sec;
            continue;
        }
        if (fmt == ConfigFileFormat::Ini && !targetSec.trimmed().isEmpty() && curSec != targetSec.trimmed())
            continue;
        QString k, v;
        if (parseKeyValueLine(line, &k, &v, nullptr, nullptr) && k == targetKey.trimmed()) {
            if (outVal)
                *outVal = v;
            return true;
        }
    }
    return false;
}

QString formatCommentLine(const QString &raw)
{
    const QString t = raw.trimmed();
    if (t.isEmpty())
        return {};
    if (t.startsWith(QLatin1Char('#')) || t.startsWith(QLatin1Char(';')) || t.startsWith(QStringLiteral("//")))
        return t;
    return QStringLiteral("# ") + t;
}

bool parseHostsLine(const QString &line, QString *outIp, QStringList *outHosts,
                    QString *outSep, QString *outSuffixComment)
{
    const QString trimmed = line.trimmed();
    if (trimmed.isEmpty() || trimmed.startsWith(QLatin1Char('#')))
        return false;
    QString body = line;
    QString comment;
    const int hashIdx = line.indexOf(QLatin1Char('#'));
    if (hashIdx >= 0) {
        comment = line.mid(hashIdx);
        body = line.left(hashIdx);
    }
    int pos = 0;
    while (pos < body.size() && body.at(pos).isSpace())
        ++pos;
    int ipEnd = pos;
    while (ipEnd < body.size() && !body.at(ipEnd).isSpace())
        ++ipEnd;
    if (ipEnd <= pos)
        return false;
    const QString ip = body.mid(pos, ipEnd - pos);
    int sepEnd = ipEnd;
    while (sepEnd < body.size() && body.at(sepEnd).isSpace())
        ++sepEnd;
    if (sepEnd <= ipEnd)
        return false;
    const QString sep = body.mid(ipEnd, sepEnd - ipEnd);
    const QString rest = body.mid(sepEnd).trimmed();
    if (rest.isEmpty())
        return false;
    const QStringList hosts = rest.split(QRegularExpression(QStringLiteral(R"(\s+)")), Qt::SkipEmptyParts);
    if (hosts.isEmpty())
        return false;

    if (outIp)
        *outIp = ip;
    if (outHosts)
        *outHosts = hosts;
    if (outSep)
        *outSep = sep;
    if (outSuffixComment)
        *outSuffixComment = comment;
    return true;
}

bool readHostsIpForHostname(const QString &text, const QString &targetHost, QString *outIp)
{
    const QString want = targetHost.trimmed();
    if (want.isEmpty())
        return false;
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (QString line : lines) {
        if (line.endsWith(QLatin1Char('\r')))
            line.chop(1);
        QString ip;
        QStringList hosts;
        if (parseHostsLine(line, &ip, &hosts, nullptr, nullptr) && hosts.contains(want)) {
            if (outIp)
                *outIp = ip;
            return true;
        }
    }
    return false;
}

bool readFileBytesMaybePrivileged(const QString &filePath,
                                  const QString &runAsUser,
                                  const QString &runAsPassword,
                                  QByteArray *outBytes,
                                  QString *outError)
{
    QFile f(filePath);
    if (f.exists() && f.open(QIODevice::ReadOnly)) {
        if (outBytes)
            *outBytes = f.readAll();
        f.close();
        return true;
    }
    if (!isCurrentSystemUser(runAsUser) && !runAsPassword.isEmpty()) {
        QByteArray so, se;
        bool canceled = false;
        QString err;
        const QString cmd = QStringLiteral("cat -- %1").arg(shellQuote(filePath));
        if (runShellAsUser(runAsUser.trimmed(), runAsPassword, cmd, {}, &so, &se, &canceled, &err)) {
            if (outBytes)
                *outBytes = so;
            return true;
        }
        if (outError)
            *outError = QStringLiteral("以用户 %1 读取配置文件失败：%2").arg(runAsUser.trimmed(), err);
        return false;
    }
    if (outError) {
        if (QFileInfo::exists(filePath)) {
            const QString owner = fileOwnerName(filePath);
            *outError = QStringLiteral("当前用户无权读取配置文件（属主：%1）：%2，请指定执行用户并输入密码")
                            .arg(owner.isEmpty() ? QStringLiteral("其他用户") : owner, filePath);
        } else {
            *outError = QStringLiteral("目标配置文件不存在或不可读：%1").arg(filePath);
        }
    }
    return false;
}

bool readFileTextMaybePrivileged(const QString &filePath,
                                 const QString &runAsUser,
                                 const QString &runAsPassword,
                                 QString *outText,
                                 QString *outError,
                                 const QString &encoding = QString(),
                                 QByteArray *outRawBytes = nullptr,
                                 QString *outDetectedEncoding = nullptr)
{
    QByteArray raw;
    if (!readFileBytesMaybePrivileged(filePath, runAsUser, runAsPassword, &raw, outError))
        return false;
    if (outRawBytes)
        *outRawBytes = raw;
    if (outText)
        *outText = decodeBytesWithEncoding(raw, encoding, outDetectedEncoding);
    else if (outDetectedEncoding)
        decodeBytesWithEncoding(raw, encoding, outDetectedEncoding);
    return true;
}

// ============================================================================
// 零依赖多层级 XML 解析 / XPath 风格路径匹配 / 序列化引擎（基于 Qt5::Core QXmlStream）
// ============================================================================

struct XmlDomNode
{
    enum class Kind { Document, Element, Text, CData, Comment, ProcessingInstruction, Dtd };
    Kind kind = Kind::Element;
    QString name;
    QString text;
    QVector<QPair<QString, QString>> attributes;
    QVector<XmlDomNode> children;

    int findAttrIndex(const QString &attrName) const
    {
        for (int i = 0; i < attributes.size(); ++i) {
            if (attributes.at(i).first == attrName)
                return i;
        }
        return -1;
    }

    QString attrValue(const QString &attrName, bool *exists = nullptr) const
    {
        const int idx = findAttrIndex(attrName);
        if (idx >= 0) {
            if (exists)
                *exists = true;
            return attributes.at(idx).second;
        }
        if (exists)
            *exists = false;
        return {};
    }

    void setAttr(const QString &attrName, const QString &val)
    {
        const int idx = findAttrIndex(attrName);
        if (idx >= 0)
            attributes[idx].second = val;
        else
            attributes.append({attrName, val});
    }

    bool removeAttr(const QString &attrName)
    {
        const int idx = findAttrIndex(attrName);
        if (idx < 0)
            return false;
        attributes.removeAt(idx);
        return true;
    }

    bool hasElementChildren() const
    {
        for (const XmlDomNode &c : children) {
            if (c.kind == Kind::Element)
                return true;
        }
        return false;
    }

    QString leafText() const
    {
        QString out;
        for (const XmlDomNode &c : children) {
            if (c.kind == Kind::Text || c.kind == Kind::CData)
                out += c.text;
        }
        return out.trimmed();
    }

    void setLeafText(const QString &val)
    {
        for (int i = children.size() - 1; i >= 0; --i) {
            if (children.at(i).kind == Kind::Text || children.at(i).kind == Kind::CData)
                children.removeAt(i);
        }
        XmlDomNode t;
        t.kind = Kind::Text;
        t.text = val;
        children.append(t);
    }
};

struct XmlDocumentInfo
{
    bool hasXmlDecl = false;
    QString version = QStringLiteral("1.0");
    QString encoding;
    XmlDomNode root;
};

bool parseXmlDocument(const QString &text, XmlDocumentInfo *outDoc, QString *outError)
{
    XmlDocumentInfo doc;
    doc.root.kind = XmlDomNode::Kind::Document;

    QXmlStreamReader xr(text);
    QVector<XmlDomNode *> stack;
    stack.append(&doc.root);

    while (!xr.atEnd()) {
        const auto tok = xr.readNext();
        if (tok == QXmlStreamReader::StartDocument) {
            if (!xr.documentVersion().isEmpty() || text.trimmed().startsWith(QStringLiteral("<?xml"))) {
                doc.hasXmlDecl = true;
                if (!xr.documentVersion().isEmpty())
                    doc.version = xr.documentVersion().toString();
                if (!xr.documentEncoding().isEmpty())
                    doc.encoding = xr.documentEncoding().toString();
            }
        } else if (tok == QXmlStreamReader::StartElement) {
            XmlDomNode elem;
            elem.kind = XmlDomNode::Kind::Element;
            elem.name = xr.qualifiedName().toString();
            for (const QXmlStreamAttribute &a : xr.attributes())
                elem.attributes.append({a.qualifiedName().toString(), a.value().toString()});
            stack.last()->children.append(elem);
            stack.append(&stack.last()->children.last());
        } else if (tok == QXmlStreamReader::EndElement) {
            if (stack.size() > 1)
                stack.removeLast();
        } else if (tok == QXmlStreamReader::Characters) {
            if (xr.isCDATA()) {
                XmlDomNode cd;
                cd.kind = XmlDomNode::Kind::CData;
                cd.text = xr.text().toString();
                stack.last()->children.append(cd);
            } else if (!xr.isWhitespace()) {
                XmlDomNode tn;
                tn.kind = XmlDomNode::Kind::Text;
                tn.text = xr.text().toString();
                stack.last()->children.append(tn);
            }
        } else if (tok == QXmlStreamReader::Comment) {
            XmlDomNode cm;
            cm.kind = XmlDomNode::Kind::Comment;
            cm.text = xr.text().toString();
            stack.last()->children.append(cm);
        } else if (tok == QXmlStreamReader::ProcessingInstruction) {
            XmlDomNode pi;
            pi.kind = XmlDomNode::Kind::ProcessingInstruction;
            pi.name = xr.processingInstructionTarget().toString();
            pi.text = xr.processingInstructionData().toString();
            stack.last()->children.append(pi);
        } else if (tok == QXmlStreamReader::DTD) {
            XmlDomNode dt;
            dt.kind = XmlDomNode::Kind::Dtd;
            dt.text = xr.text().toString();
            stack.last()->children.append(dt);
        }
    }

    if (xr.hasError()) {
        if (outError) {
            *outError = QStringLiteral("XML 解析失败（第 %1 行，第 %2 列）：%3")
                            .arg(xr.lineNumber())
                            .arg(xr.columnNumber())
                            .arg(xr.errorString());
        }
        return false;
    }
    if (outDoc)
        *outDoc = std::move(doc);
    return true;
}

void writeXmlDomNode(QXmlStreamWriter &xw, const XmlDomNode &node)
{
    switch (node.kind) {
    case XmlDomNode::Kind::Document:
        for (const XmlDomNode &c : node.children)
            writeXmlDomNode(xw, c);
        break;
    case XmlDomNode::Kind::Element:
        xw.writeStartElement(node.name);
        for (const auto &a : node.attributes)
            xw.writeAttribute(a.first, a.second);
        for (const XmlDomNode &c : node.children)
            writeXmlDomNode(xw, c);
        xw.writeEndElement();
        break;
    case XmlDomNode::Kind::Text:
        xw.writeCharacters(node.text);
        break;
    case XmlDomNode::Kind::CData:
        xw.writeCDATA(node.text);
        break;
    case XmlDomNode::Kind::Comment:
        xw.writeComment(node.text);
        break;
    case XmlDomNode::Kind::ProcessingInstruction:
        xw.writeProcessingInstruction(node.name, node.text);
        break;
    case XmlDomNode::Kind::Dtd:
        xw.writeDTD(node.text);
        break;
    }
}

QString serializeXmlDocument(const XmlDocumentInfo &doc, const QString &lineEnding)
{
    QString out;
    QXmlStreamWriter xw(&out);
    xw.setAutoFormatting(true);
    xw.setAutoFormattingIndent(2);
    if (doc.hasXmlDecl) {
        if (!doc.encoding.isEmpty())
            out += QStringLiteral("<?xml version=\"%1\" encoding=\"%2\"?>\n").arg(doc.version, doc.encoding);
        else
            out += QStringLiteral("<?xml version=\"%1\"?>\n").arg(doc.version);
    }
    writeXmlDomNode(xw, doc.root);
    if (out.startsWith(QLatin1Char('\n')))
        out.remove(0, 1);
    if (!out.endsWith(QLatin1Char('\n')))
        out.append(QLatin1Char('\n'));
    if (lineEnding == QStringLiteral("\r\n"))
        out.replace(QLatin1Char('\n'), QStringLiteral("\r\n"));
    return out;
}

struct XmlPathSegment
{
    QString tag;
    int oneBasedIndex = 0;
    QString predAttr;
    QString predVal;
};

bool parseXmlPathSegments(const QString &rawPath, QVector<XmlPathSegment> *outSegs, QString *outError)
{
    outSegs->clear();
    const QString cleaned = rawPath.trimmed();
    if (cleaned.isEmpty())
        return true;

    QStringList rawParts;
    QString cur;
    bool inSingle = false;
    bool inDouble = false;
    for (int i = 0; i < cleaned.size(); ++i) {
        const QChar ch = cleaned.at(i);
        if (ch == QLatin1Char('\'') && !inDouble) {
            inSingle = !inSingle;
            cur.append(ch);
        } else if (ch == QLatin1Char('"') && !inSingle) {
            inDouble = !inDouble;
            cur.append(ch);
        } else if (ch == QLatin1Char('/') && !inSingle && !inDouble) {
            if (!cur.trimmed().isEmpty())
                rawParts.append(cur.trimmed());
            cur.clear();
        } else {
            cur.append(ch);
        }
    }
    if (!cur.trimmed().isEmpty())
        rawParts.append(cur.trimmed());

    static const QRegularExpression segRe(QStringLiteral(R"(^([^\[\]\s]+)(?:\[(.+)\])?$)"));
    static const QRegularExpression predAttrRe(QStringLiteral(R"re(^@?([^\s=]+)\s*=\s*(?:"([^"]*)"|'([^']*)'|([^\s\]]+))$)re"));

    for (const QString &part : rawParts) {
        const QRegularExpressionMatch m = segRe.match(part);
        if (!m.hasMatch()) {
            if (outError)
                *outError = QStringLiteral("XML 路径段语法无效：%1").arg(part);
            return false;
        }
        XmlPathSegment seg;
        seg.tag = m.captured(1);
        const QString pred = m.captured(2).trimmed();
        if (!pred.isEmpty()) {
            bool isNum = false;
            const int idx = pred.toInt(&isNum);
            if (isNum && idx >= 1) {
                seg.oneBasedIndex = idx;
            } else {
                const QRegularExpressionMatch pm = predAttrRe.match(pred);
                if (!pm.hasMatch()) {
                    if (outError)
                        *outError = QStringLiteral("XML 路径条件无效（支持 [序号] 或 [属性=\"值\"]）：%1").arg(part);
                    return false;
                }
                seg.predAttr = pm.captured(1);
                if (!pm.captured(2).isNull())
                    seg.predVal = pm.captured(2);
                else if (!pm.captured(3).isNull())
                    seg.predVal = pm.captured(3);
                else
                    seg.predVal = pm.captured(4);
            }
        }
        outSegs->append(seg);
    }
    return true;
}

bool matchXmlSegment(const XmlDomNode &node, const XmlPathSegment &seg)
{
    if (node.kind != XmlDomNode::Kind::Element || node.name != seg.tag)
        return false;
    if (!seg.predAttr.isEmpty()) {
        bool exists = false;
        const QString v = node.attrValue(seg.predAttr, &exists);
        return exists && v == seg.predVal;
    }
    return true;
}

XmlDomNode *findOrCreateXmlNode(XmlDomNode *parent,
                                const QVector<XmlPathSegment> &segs,
                                bool createMissing,
                                XmlDomNode **outParent = nullptr,
                                int *outChildIdx = nullptr)
{
    XmlDomNode *cur = parent;
    XmlDomNode *lastParent = nullptr;
    int lastIdx = -1;

    for (int s = 0; s < segs.size(); ++s) {
        const XmlPathSegment &seg = segs.at(s);
        int matchedIdx = -1;
        int sameTagCount = 0;
        for (int i = 0; i < cur->children.size(); ++i) {
            const XmlDomNode &ch = cur->children.at(i);
            if (ch.kind != XmlDomNode::Kind::Element || ch.name != seg.tag)
                continue;
            ++sameTagCount;
            if (seg.oneBasedIndex > 0) {
                if (sameTagCount == seg.oneBasedIndex) {
                    matchedIdx = i;
                    break;
                }
            } else if (matchXmlSegment(ch, seg)) {
                matchedIdx = i;
                break;
            }
        }

        if (matchedIdx < 0) {
            if (!createMissing)
                return nullptr;
            XmlDomNode added;
            added.kind = XmlDomNode::Kind::Element;
            added.name = seg.tag;
            if (!seg.predAttr.isEmpty())
                added.setAttr(seg.predAttr, seg.predVal);
            cur->children.append(added);
            matchedIdx = cur->children.size() - 1;
        }
        lastParent = cur;
        lastIdx = matchedIdx;
        cur = &cur->children[matchedIdx];
    }

    if (outParent)
        *outParent = lastParent;
    if (outChildIdx)
        *outChildIdx = lastIdx;
    return cur;
}

QString normalizeXmlAttrName(const QString &rawKey)
{
    QString k = rawKey.trimmed();
    if (k.startsWith(QLatin1Char('@')))
        k.remove(0, 1);
    return k.trimmed();
}

void collectXmlEntriesRecursive(const XmlDomNode &parent, const QString &prefixPath,
                                QVector<ConfigKeyEntry> *outEntries)
{
    QHash<QString, int> tagTotals;
    for (const XmlDomNode &c : parent.children) {
        if (c.kind == XmlDomNode::Kind::Element)
            tagTotals[c.name] = tagTotals.value(c.name) + 1;
    }
    QHash<QString, int> tagSeen;
    static const QStringList kIdAttrs = {
        QStringLiteral("id"), QStringLiteral("name"), QStringLiteral("key"),
        QStringLiteral("protocol"), QStringLiteral("path")
    };

    for (const XmlDomNode &c : parent.children) {
        if (c.kind != XmlDomNode::Kind::Element)
            continue;
        const int seq = tagSeen.value(c.name) + 1;
        tagSeen[c.name] = seq;

        QString seg = c.name;
        if (tagTotals.value(c.name) > 1) {
            QString disamb;
            for (const QString &idAttr : kIdAttrs) {
                bool exists = false;
                const QString val = c.attrValue(idAttr, &exists);
                if (exists && !val.isEmpty() && !val.contains(QLatin1Char('"'))) {
                    disamb = QStringLiteral("[%1=\"%2\"]").arg(idAttr, val);
                    break;
                }
            }
            if (disamb.isEmpty())
                disamb = QStringLiteral("[%1]").arg(seq);
            seg += disamb;
        }
        const QString myPath = prefixPath.isEmpty() ? seg : (prefixPath + QLatin1Char('/') + seg);

        for (const auto &a : c.attributes)
            outEntries->append(ConfigKeyEntry{myPath, QLatin1Char('@') + a.first, a.second});
        if (!c.hasElementChildren()) {
            const QString txt = c.leafText();
            if (!txt.isEmpty() || c.attributes.isEmpty())
                outEntries->append(ConfigKeyEntry{myPath, QString(), txt});
        } else {
            collectXmlEntriesRecursive(c, myPath, outEntries);
        }
    }
}

bool readXmlNodeValue(const QString &xmlText, const QString &path, const QString &rawAttr,
                      QString *outVal, bool *outFound)
{
    XmlDocumentInfo doc;
    if (!parseXmlDocument(xmlText, &doc, nullptr)) {
        if (outFound)
            *outFound = false;
        return false;
    }
    QVector<XmlPathSegment> segs;
    if (!parseXmlPathSegments(path, &segs, nullptr) || segs.isEmpty()) {
        if (outFound)
            *outFound = false;
        return false;
    }
    XmlDomNode *node = findOrCreateXmlNode(&doc.root, segs, false);
    if (!node) {
        if (outFound)
            *outFound = false;
        return true;
    }
    const QString attr = normalizeXmlAttrName(rawAttr);
    if (!attr.isEmpty()) {
        bool exists = false;
        const QString v = node->attrValue(attr, &exists);
        if (outFound)
            *outFound = exists;
        if (outVal)
            *outVal = v;
        return true;
    }
    if (outFound)
        *outFound = true;
    if (outVal)
        *outVal = node->leafText();
    return true;
}

bool looksLikeXmlContent(const QString &filePath, const QString &text)
{
    if (filePath.trimmed().toLower().endsWith(QStringLiteral(".xml")))
        return true;
    const QString t = text.trimmed();
    return t.startsWith(QStringLiteral("<?xml")) || (t.startsWith(QLatin1Char('<')) && t.endsWith(QLatin1Char('>')));
}

} // namespace

QString decodeBytesWithEncoding(const QByteArray &raw, const QString &encoding,
                                QString *outDetectedEncoding)
{
    const QString enc = encoding.trimmed().toUpper();
    const bool hasUtf8Bom = raw.startsWith("\xEF\xBB\xBF");

    if (enc == QLatin1String("GBK") || enc == QLatin1String("GB18030") || enc == QLatin1String("GB2312")) {
        if (outDetectedEncoding)
            *outDetectedEncoding = QStringLiteral("GB18030");
        if (QTextCodec *codec = QTextCodec::codecForName("GB18030"))
            return codec->toUnicode(raw);
        return QString::fromLocal8Bit(raw);
    }
    if (enc == QLatin1String("ISO-8859-1") || enc == QLatin1String("LATIN1")) {
        if (outDetectedEncoding)
            *outDetectedEncoding = QStringLiteral("ISO-8859-1");
        return QString::fromLatin1(raw);
    }
    if (enc == QLatin1String("UTF-8-BOM")) {
        if (outDetectedEncoding)
            *outDetectedEncoding = QStringLiteral("UTF-8-BOM");
        return QString::fromUtf8(hasUtf8Bom ? raw.mid(3) : raw);
    }
    if (enc == QLatin1String("UTF-8") || enc == QLatin1String("UTF8")) {
        if (outDetectedEncoding)
            *outDetectedEncoding = QStringLiteral("UTF-8");
        return QString::fromUtf8(hasUtf8Bom ? raw.mid(3) : raw);
    }

    // 自动识别：先判 UTF-8 BOM -> 严格 UTF-8 解码 -> 非法字节序列则回退 GB18030
    if (hasUtf8Bom) {
        if (outDetectedEncoding)
            *outDetectedEncoding = QStringLiteral("UTF-8-BOM");
        return QString::fromUtf8(raw.mid(3));
    }
    QTextCodec::ConverterState state;
    QTextCodec *utf8 = QTextCodec::codecForName("UTF-8");
    const QString decoded = utf8 ? utf8->toUnicode(raw.constData(), raw.size(), &state) : QString::fromUtf8(raw);
    if (state.invalidChars > 0) {
        if (QTextCodec *gb = QTextCodec::codecForName("GB18030")) {
            if (outDetectedEncoding)
                *outDetectedEncoding = QStringLiteral("GB18030");
            return gb->toUnicode(raw);
        }
    }
    if (outDetectedEncoding)
        *outDetectedEncoding = QStringLiteral("UTF-8");
    return decoded;
}

QByteArray encodeTextWithEncoding(const QString &text, const QString &encoding)
{
    const QString enc = encoding.trimmed().toUpper();
    if (enc == QLatin1String("GBK") || enc == QLatin1String("GB18030") || enc == QLatin1String("GB2312")) {
        if (QTextCodec *codec = QTextCodec::codecForName("GB18030"))
            return codec->fromUnicode(text);
        return text.toLocal8Bit();
    }
    if (enc == QLatin1String("ISO-8859-1") || enc == QLatin1String("LATIN1"))
        return text.toLatin1();
    if (enc == QLatin1String("UTF-8-BOM"))
        return QByteArray("\xEF\xBB\xBF") + text.toUtf8();
    return text.toUtf8();
}

QVector<ConfigKeyEntry> inspectConfigFileKeys(const QString &filePath, QString *error,
                                              const QString &runAsUser, const QString &runAsPassword,
                                              const QString &encoding)
{
    QVector<ConfigKeyEntry> entries;
    QString text;
    if (!readFileTextMaybePrivileged(filePath, runAsUser, runAsPassword, &text, error, encoding))
        return entries;
    if (looksLikeXmlContent(filePath, text)) {
        XmlDocumentInfo doc;
        if (parseXmlDocument(text, &doc, error)) {
            collectXmlEntriesRecursive(doc.root, QString(), &entries);
            // 标记为 XML 条目，便于 UI 弹窗自动识别为 ConfigFileFormat::Xml
            for (ConfigKeyEntry &e : entries)
                e.section = QStringLiteral("xml:") + e.section;
            return entries;
        }
        return entries;
    }
    const QStringList lines = text.split(QLatin1Char('\n'));
    const bool looksLikeHosts = (QFileInfo(filePath).fileName().compare(QStringLiteral("hosts"), Qt::CaseInsensitive) == 0);
    QString curSec;
    for (QString line : lines) {
        if (line.endsWith(QLatin1Char('\r')))
            line.chop(1);
        const QString trimmed = line.trimmed();
        if (!looksLikeHosts) {
            QString sec;
            if (parseIniSectionHeader(trimmed, &sec)) {
                curSec = sec;
                continue;
            }
            QString k, v;
            if (parseKeyValueLine(line, &k, &v, nullptr, nullptr))
                entries.append(ConfigKeyEntry{curSec, k, v});
        }
    }
    // 如果是 /etc/hosts 或未识别出任何 Key=Value，则自动按 Hosts/TAB 映射解析（IP<TAB>主机名）
    if (looksLikeHosts || entries.isEmpty()) {
        for (QString line : lines) {
            if (line.endsWith(QLatin1Char('\r')))
                line.chop(1);
            QString ip;
            QStringList hosts;
            if (parseHostsLine(line, &ip, &hosts, nullptr, nullptr)) {
                for (const QString &h : hosts)
                    entries.append(ConfigKeyEntry{QStringLiteral("hosts"), h, ip});
            }
        }
    }
    return entries;
}

namespace {

struct BatchTemplateOptions
{
    int startIndex = 1;
    bool iniMerge = true;
    bool replaceKeys = false;                       // mode=replace_keys：原位整组替换已有同名键行（支持空白/TAB/=）
    QString conflict = QStringLiteral("overwrite"); // replace_all / continue / overwrite
    QString pos = QStringLiteral("bottom");         // top / before / replace_before / bottom
    QString anchor;                                 // 指定锚点节名（如 server）
    QString scopeSection;                           // section=节名：限定 replace_keys 仅在指定 [Section] 内替换
};

BatchTemplateOptions parseBatchTemplateOptions(const QString &sectionOptions)
{
    BatchTemplateOptions opt;
    const QString s = sectionOptions.trimmed();
    if (s.isEmpty())
        return opt;

    bool plainIntOk = false;
    const int plainInt = s.toInt(&plainIntOk);
    if (plainIntOk) {
        opt.startIndex = plainInt;
        return opt;
    }

    for (const QString &part : s.split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
        const int eq = part.indexOf(QLatin1Char('='));
        if (eq <= 0)
            continue;
        const QString k = part.left(eq).trimmed().toLower();
        const QString vRaw = part.mid(eq + 1).trimmed();
        const QString v = vRaw.toLower();
        if (k == QStringLiteral("start") || k == QStringLiteral("index")) {
            bool ok = false;
            const int n = v.toInt(&ok);
            if (ok)
                opt.startIndex = n;
        } else if (k == QStringLiteral("mode")) {
            if (v == QStringLiteral("replace_keys") || v == QStringLiteral("replace_same_keys")) {
                opt.iniMerge = false;
                opt.replaceKeys = true;
            } else {
                opt.replaceKeys = false;
                opt.iniMerge = !(v == QStringLiteral("raw") || v == QStringLiteral("raw_block") || v == QStringLiteral("append"));
            }
        } else if (k == QStringLiteral("conflict") || k == QStringLiteral("seq")) {
            if (v == QStringLiteral("replace_all") || v == QStringLiteral("clear") || v == QStringLiteral("continue"))
                opt.conflict = (v == QStringLiteral("clear")) ? QStringLiteral("replace_all") : v;
            else
                opt.conflict = QStringLiteral("overwrite");
        } else if (k == QStringLiteral("pos") || k == QStringLiteral("place")) {
            if (v == QStringLiteral("top") || v == QStringLiteral("before") || v == QStringLiteral("replace_before"))
                opt.pos = v;
            else
                opt.pos = QStringLiteral("bottom");
        } else if (k == QStringLiteral("anchor") || k == QStringLiteral("before")) {
            QString a = vRaw;
            if (a.startsWith(QLatin1Char('[')) && a.endsWith(QLatin1Char(']')) && a.size() >= 2)
                a = a.mid(1, a.size() - 2).trimmed();
            opt.anchor = a;
        } else if (k == QStringLiteral("section") || k == QStringLiteral("in_section")) {
            QString sec = vRaw;
            if (sec.startsWith(QLatin1Char('[')) && sec.endsWith(QLatin1Char(']')) && sec.size() >= 2)
                sec = sec.mid(1, sec.size() - 2).trimmed();
            opt.scopeSection = sec;
        }
    }
    return opt;
}

int findSectionHeaderLine(const QStringList &lines, const QString &secName)
{
    if (secName.isEmpty())
        return -1;
    int ciMatch = -1;
    for (int i = 0; i < lines.size(); ++i) {
        QString sec;
        if (parseIniSectionHeader(lines.at(i).trimmed(), &sec)) {
            if (sec == secName)
                return i;
            if (ciMatch < 0 && sec.compare(secName, Qt::CaseInsensitive) == 0)
                ciMatch = i;
        }
    }
    return ciMatch;
}

QString expandBatchTemplateItemText(const QString &tpl, int seqIndex, const QStringList &cols);

// 识别模板中所有包含“数字序号键（{INDEX}=... / {SEQ}=...）”的目标节名：
// 既包含静态共享索引节（如 [NODE__NO_NAME]），也包含按 A 列展开后的动态节（如 [{ITEM}] -> [like]）。
QStringList detectIndexSectionsForBatch(const QString &templateText, const QVector<QStringList> &items)
{
    QString norm = templateText;
    norm.replace(QStringLiteral("\\n"), QStringLiteral("\n"));
    norm.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    norm.replace(QLatin1Char('\r'), QLatin1Char('\n'));

    QStringList result;
    QString curTplSec;
    for (const QString &rawLn : norm.split(QLatin1Char('\n'))) {
        const QString t = rawLn.trimmed();
        if (t.isEmpty())
            continue;
        QString sec;
        if (parseIniSectionHeader(t, &sec)) {
            curTplSec = sec;
            continue;
        }
        // 判断该行是否以 {INDEX} 或 {SEQ} 作为键（例如 "{INDEX}=15000" 或 "{INDEX}={ITEM}"）
        const int eq = t.indexOf(QLatin1Char('='));
        const QString lhs = (eq > 0) ? t.left(eq).trimmed() : QString();
        const bool isIndexKeyLine = lhs.contains(QStringLiteral("{INDEX")) || lhs.contains(QStringLiteral("{SEQ"));
        if (!isIndexKeyLine || curTplSec.isEmpty())
            continue;

        const bool isDynamicSec = curTplSec.contains(QStringLiteral("{ITEM}"))
            || curTplSec.contains(QStringLiteral("{COL"));
        if (!isDynamicSec) {
            if (!result.contains(curTplSec))
                result.append(curTplSec);
        } else {
            for (const QStringList &cols : items) {
                const QString expSec = expandBatchTemplateItemText(curTplSec, 0, cols).trimmed();
                if (!expSec.isEmpty() && !result.contains(expSec))
                    result.append(expSec);
            }
        }
    }
    return result;
}

int maxNumericKeyInSection(const QStringList &lines, const QString &secName, bool *outFoundAny = nullptr)
{
    int maxVal = 0;
    bool foundAny = false;
    QString curSec;
    for (const QString &rawLn : lines) {
        const QString t = rawLn.trimmed();
        QString sec;
        if (parseIniSectionHeader(t, &sec)) {
            curSec = sec;
            continue;
        }
        if (curSec != secName)
            continue;
        QString k, v;
        if (parseKeyValueLine(rawLn, &k, &v, nullptr, nullptr)) {
            bool ok = false;
            const int n = k.trimmed().toInt(&ok);
            if (ok) {
                if (!foundAny || n > maxVal)
                    maxVal = n;
                foundAny = true;
            }
        }
    }
    if (outFoundAny)
        *outFoundAny = foundAny;
    return maxVal;
}

void removeNumericKeysInSection(QStringList *lines, const QString &secName)
{
    QString curSec;
    for (int i = 0; i < lines->size();) {
        const QString t = lines->at(i).trimmed();
        QString sec;
        if (parseIniSectionHeader(t, &sec)) {
            curSec = sec;
            ++i;
            continue;
        }
        if (curSec == secName) {
            QString k, v;
            if (parseKeyValueLine(lines->at(i), &k, &v, nullptr, nullptr)) {
                bool ok = false;
                k.trimmed().toInt(&ok);
                if (ok) {
                    lines->removeAt(i);
                    continue;
                }
            }
        }
        ++i;
    }
}

QVector<QStringList> parseBatchTemplateItems(const QString &itemsSpec)
{
    QVector<QStringList> out;
    QString norm = itemsSpec;
    norm.replace(QStringLiteral("\\n"), QStringLiteral("\n"));
    norm.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    norm.replace(QLatin1Char('\r'), QLatin1Char('\n'));

    QStringList rawEntries;
    if (norm.contains(QLatin1Char('\n')) || norm.contains(QLatin1Char(';'))) {
        for (const QString &ln : norm.split(QRegularExpression(QStringLiteral("[\\n;]")), Qt::SkipEmptyParts)) {
            const QString t = ln.trimmed();
            if (!t.isEmpty())
                rawEntries.append(t);
        }
    } else {
        for (const QString &tok : norm.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            const QString t = tok.trimmed();
            if (!t.isEmpty())
                rawEntries.append(t);
        }
    }

    for (const QString &entry : rawEntries) {
        QStringList cols;
        if (entry.contains(QLatin1Char('|'))) {
            for (const QString &c : entry.split(QLatin1Char('|')))
                cols.append(c.trimmed());
        } else if (entry.contains(QLatin1Char('\t'))) {
            for (const QString &c : entry.split(QLatin1Char('\t')))
                cols.append(c.trimmed());
        } else if (entry.contains(QLatin1Char(','))) {
            for (const QString &c : entry.split(QLatin1Char(',')))
                cols.append(c.trimmed());
        } else {
            cols.append(entry);
        }
        if (!cols.isEmpty() && !cols.first().isEmpty())
            out.append(cols);
    }
    return out;
}

QString expandBatchTemplateItemText(const QString &tpl, int seqIndex, const QStringList &cols)
{
    QString out = tpl;
    out.replace(QStringLiteral("\\n"), QStringLiteral("\n"));
    out.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    out.replace(QLatin1Char('\r'), QLatin1Char('\n'));

    // 支持 {INDEX:02} / {SEQ:03} 等补零格式
    static const QRegularExpression padRe(QStringLiteral(R"(\{(?:INDEX|SEQ):0?(\d+)\})"));
    QRegularExpressionMatchIterator it = padRe.globalMatch(out);
    QList<QRegularExpressionMatch> matches;
    while (it.hasNext())
        matches.append(it.next());
    for (int i = matches.size() - 1; i >= 0; --i) {
        const QRegularExpressionMatch &m = matches.at(i);
        const int width = qBound(1, m.captured(1).toInt(), 8);
        const QString num = QStringLiteral("%1").arg(seqIndex, width, 10, QLatin1Char('0'));
        out.replace(m.capturedStart(), m.capturedLength(), num);
    }

    const QString seqStr = QString::number(seqIndex);
    out.replace(QStringLiteral("{INDEX}"), seqStr);
    out.replace(QStringLiteral("{SEQ}"), seqStr);
    out.replace(QStringLiteral("{ITEM}"), cols.value(0));
    for (int c = 0; c < cols.size(); ++c)
        out.replace(QStringLiteral("{COL%1}").arg(c + 1), cols.at(c));
    return out;
}

void upsertIniKeyInLines(QStringList *lines, const QString &secName,
                         const QString &key, const QString &val)
{
    const bool checkSec = !secName.isEmpty();
    QString curSec;
    int foundLine = -1;
    int secHeaderLine = -1;
    int secLastContentLine = -1;
    for (int i = 0; i < lines->size(); ++i) {
        const QString trimmed = lines->at(i).trimmed();
        QString sec;
        if (parseIniSectionHeader(trimmed, &sec)) {
            curSec = sec;
            if (checkSec && curSec == secName) {
                secHeaderLine = i;
                secLastContentLine = i;
            }
            continue;
        }
        if (checkSec && curSec == secName && !trimmed.isEmpty())
            secLastContentLine = i;
        if (checkSec && curSec != secName)
            continue;
        QString k, v, prefix, suffix;
        if (parseKeyValueLine(lines->at(i), &k, &v, &prefix, &suffix) && k == key) {
            foundLine = i;
            break;
        }
    }
    if (foundLine >= 0) {
        QString k, oldV, prefix, suffix;
        parseKeyValueLine(lines->at(foundLine), &k, &oldV, &prefix, &suffix);
        (*lines)[foundLine] = prefix + val + suffix;
        return;
    }
    const QString newLine = QStringLiteral("%1=%2").arg(key, val);
    if (checkSec) {
        if (secHeaderLine >= 0) {
            lines->insert(secLastContentLine + 1, newLine);
        } else {
            if (!lines->isEmpty() && !lines->last().trimmed().isEmpty())
                lines->append(QString());
            lines->append(QStringLiteral("[%1]").arg(secName));
            lines->append(newLine);
        }
    } else {
        lines->append(newLine);
    }
}

bool applyBatchTemplateToLines(QStringList *lines,
                               const QString &sectionOptions,
                               const QString &itemsSpec,
                               const QString &templateText,
                               int *outAppliedOps,
                               QString *outError)
{
    const QVector<QStringList> items = parseBatchTemplateItems(itemsSpec);
    if (items.isEmpty()) {
        if (outError)
            *outError = QStringLiteral("批量模板清单数据（A 列）不能为空");
        return false;
    }
    if (templateText.trimmed().isEmpty()) {
        if (outError)
            *outError = QStringLiteral("批量模板内容（B 列）不能为空");
        return false;
    }

    const BatchTemplateOptions opt = parseBatchTemplateOptions(sectionOptions);
    int effectiveStart = opt.startIndex;

    // 1. 若选择“放在指定 [节] 前面并清空该节之前的全部旧配置”，先移除 [anchor] 之前所有行
    if (opt.pos == QStringLiteral("replace_before") && !opt.anchor.isEmpty()) {
        const int anchorIdx = findSectionHeaderLine(*lines, opt.anchor);
        if (anchorIdx > 0)
            lines->erase(lines->begin(), lines->begin() + anchorIdx);
    }

    // 1.5 原位整组替换已有同名键行（如空白/TAB 或 = 分隔的多行 name tom / name jam / name tim）
    //     若显式指定 section=某节（或非 before 锚点 / 模板首行自带静态 [Section]），则严格限定在该节范围内替换，不误伤其他节同名键。
    if (opt.replaceKeys) {
        auto extractLeadingKey = [](const QString &line) -> QString {
            const QString t = line.trimmed();
            if (t.isEmpty() || t.startsWith(QLatin1Char('#')) || t.startsWith(QLatin1Char(';'))
                || (t.startsWith(QLatin1Char('[')) && t.endsWith(QLatin1Char(']')))) {
                return {};
            }
            int end = 0;
            while (end < t.size() && !t.at(end).isSpace() && t.at(end) != QLatin1Char('='))
                ++end;
            return t.left(end);
        };

        QString targetSection = opt.scopeSection.trimmed();
        if (targetSection.isEmpty() && !opt.anchor.isEmpty()
            && opt.pos != QStringLiteral("before") && opt.pos != QStringLiteral("replace_before")) {
            targetSection = opt.anchor.trimmed();
        }

        // 检查模板首行是否自带唯一静态 [Section] 头
        QString tplHeaderSection;
        {
            QString normTpl = templateText;
            normTpl.replace(QStringLiteral("\\n"), QStringLiteral("\n"));
            normTpl.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
            for (const QString &rawLn : normTpl.split(QLatin1Char('\n'))) {
                const QString t = rawLn.trimmed();
                if (t.isEmpty())
                    continue;
                QString sec;
                if (parseIniSectionHeader(t, &sec)
                    && !sec.contains(QStringLiteral("{ITEM}"))
                    && !sec.contains(QStringLiteral("{COL"))) {
                    tplHeaderSection = sec;
                }
                break;
            }
        }
        if (targetSection.isEmpty() && !tplHeaderSection.isEmpty())
            targetSection = tplHeaderSection;

        QStringList generatedLines;
        QSet<QString> targetKeys;
        for (int idx = 0; idx < items.size(); ++idx) {
            const int seq = effectiveStart + idx;
            const QString expanded = expandBatchTemplateItemText(templateText, seq, items.at(idx));
            const QStringList blockLines = expanded.split(QLatin1Char('\n'));
            for (const QString &bl : blockLines) {
                const QString trimmed = bl.trimmed();
                if (trimmed.isEmpty() && blockLines.size() > 1)
                    continue;
                QString sec;
                if (!targetSection.isEmpty() && parseIniSectionHeader(trimmed, &sec)
                    && sec.compare(targetSection, Qt::CaseInsensitive) == 0) {
                    // 按节范围替换时忽略每轮重复展开的同名 [Section] 头
                    continue;
                }
                generatedLines.append(bl);
                const QString lk = extractLeadingKey(bl);
                if (!lk.isEmpty())
                    targetKeys.insert(lk);
            }
        }

        if (!targetSection.isEmpty()) {
            const int secHeaderIdx = findSectionHeaderLine(*lines, targetSection);
            if (secHeaderIdx >= 0) {
                int secEndIdx = lines->size();
                for (int i = secHeaderIdx + 1; i < lines->size(); ++i) {
                    QString nextSec;
                    if (parseIniSectionHeader(lines->at(i).trimmed(), &nextSec)) {
                        secEndIdx = i;
                        break;
                    }
                }
                int firstMatchIdx = -1;
                QStringList keptSectionBody;
                for (int i = secHeaderIdx + 1; i < secEndIdx; ++i) {
                    const QString lk = extractLeadingKey(lines->at(i));
                    if (!lk.isEmpty() && targetKeys.contains(lk)) {
                        if (firstMatchIdx < 0)
                            firstMatchIdx = secHeaderIdx + 1 + keptSectionBody.size();
                        continue;
                    }
                    keptSectionBody.append(lines->at(i));
                }
                // 用过滤后的节体替换原 [secHeaderIdx + 1, secEndIdx)
                lines->erase(lines->begin() + secHeaderIdx + 1, lines->begin() + secEndIdx);
                for (int i = 0; i < keptSectionBody.size(); ++i)
                    lines->insert(secHeaderIdx + 1 + i, keptSectionBody.at(i));

                int insertAt = firstMatchIdx;
                if (insertAt < 0) {
                    insertAt = secHeaderIdx + 1 + keptSectionBody.size();
                    while (insertAt > secHeaderIdx + 1 && lines->at(insertAt - 1).trimmed().isEmpty())
                        --insertAt;
                }
                for (int i = 0; i < generatedLines.size(); ++i)
                    lines->insert(insertAt + i, generatedLines.at(i));
            } else {
                if (!lines->isEmpty() && !lines->last().trimmed().isEmpty())
                    lines->append(QString());
                lines->append(QStringLiteral("[%1]").arg(targetSection));
                for (const QString &gl : generatedLines)
                    lines->append(gl);
            }
            if (outAppliedOps)
                *outAppliedOps = generatedLines.size();
            return true;
        }

        int firstMatchIdx = -1;
        if (!targetKeys.isEmpty()) {
            QStringList kept;
            kept.reserve(lines->size());
            for (int i = 0; i < lines->size(); ++i) {
                const QString lk = extractLeadingKey(lines->at(i));
                if (!lk.isEmpty() && targetKeys.contains(lk)) {
                    if (firstMatchIdx < 0)
                        firstMatchIdx = kept.size();
                    continue;
                }
                kept.append(lines->at(i));
            }
            *lines = kept;
        }

        int insertAt = firstMatchIdx;
        if (insertAt < 0) {
            if (opt.pos == QStringLiteral("top")) {
                insertAt = 0;
            } else if ((opt.pos == QStringLiteral("before") || opt.pos == QStringLiteral("replace_before"))
                       && !opt.anchor.isEmpty()) {
                const int anchorIdx = findSectionHeaderLine(*lines, opt.anchor);
                insertAt = (anchorIdx >= 0) ? anchorIdx : lines->size();
            } else {
                insertAt = lines->size();
            }
        }
        for (int i = 0; i < generatedLines.size(); ++i)
            lines->insert(insertAt + i, generatedLines.at(i));

        if (outAppliedOps)
            *outAppliedOps = generatedLines.size();
        return true;
    }

    // 2. 处理目标索引节（支持 [NODE__NO_NAME] 等静态节及 [{ITEM}] 展开后的动态节）中已有的数字序号：
    //    无论 INI 按节合并还是纯文本块模式，均支持清空原有序号重排或顺着已有最大序号向下排
    const QStringList indexSections = detectIndexSectionsForBatch(templateText, items);
    if (!indexSections.isEmpty()) {
        if (opt.conflict == QStringLiteral("replace_all")) {
            for (const QString &sec : indexSections)
                removeNumericKeysInSection(lines, sec);
        } else if (opt.conflict == QStringLiteral("continue")) {
            int maxExisting = effectiveStart - 1;
            bool anyFound = false;
            for (const QString &sec : indexSections) {
                bool f = false;
                const int m = maxNumericKeyInSection(*lines, sec, &f);
                if (f && (!anyFound || m > maxExisting)) {
                    maxExisting = m;
                    anyFound = true;
                }
            }
            if (anyFound && maxExisting + 1 > effectiveStart)
                effectiveStart = maxExisting + 1;
        }
    }

    // 记录需要按位置（置顶 / 指定 [anchor] 前）成批插入的动态新节（如 [name_a]、[name_b]）
    const bool customPlacement = (opt.pos == QStringLiteral("top")
                                  || opt.pos == QStringLiteral("before")
                                  || opt.pos == QStringLiteral("replace_before"));
    QStringList deferredNewItemBlocks;

    // 解析模板原始行，用于判断当前节是否为动态节点（节名含 {ITEM}/{COL）
    QString normTpl = templateText;
    normTpl.replace(QStringLiteral("\\n"), QStringLiteral("\n"));
    normTpl.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    normTpl.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    const QStringList rawTplLines = normTpl.split(QLatin1Char('\n'));

    int applied = 0;
    for (int idx = 0; idx < items.size(); ++idx) {
        const int seq = effectiveStart + idx;
        const QString expanded = expandBatchTemplateItemText(templateText, seq, items.at(idx));
        const QStringList blockLines = expanded.split(QLatin1Char('\n'));

        if (opt.iniMerge) {
            QString curSec;
            bool curSecIsDynamic = false;
            QStringList curDeferredSecLines;
            bool deferCurrentSec = false;

            auto flushDeferredSec = [&]() {
                if (!curDeferredSecLines.isEmpty()) {
                    if (!deferredNewItemBlocks.isEmpty())
                        deferredNewItemBlocks.append(QString());
                    deferredNewItemBlocks.append(curDeferredSecLines);
                    curDeferredSecLines.clear();
                }
                deferCurrentSec = false;
            };

            for (int li = 0; li < blockLines.size(); ++li) {
                const QString &rawLn = blockLines.at(li);
                const QString tplLn = (li < rawTplLines.size()) ? rawTplLines.at(li).trimmed() : QString();
                const QString t = rawLn.trimmed();
                if (t.isEmpty())
                    continue;
                QString sec;
                if (parseIniSectionHeader(t, &sec)) {
                    flushDeferredSec();
                    curSec = sec;
                    curSecIsDynamic = tplLn.contains(QStringLiteral("{ITEM}"))
                        || tplLn.contains(QStringLiteral("{COL"));
                    if (customPlacement && curSecIsDynamic && findSectionHeaderLine(*lines, curSec) < 0) {
                        deferCurrentSec = true;
                        curDeferredSecLines.append(QStringLiteral("[%1]").arg(curSec));
                    }
                    continue;
                }
                if (t.startsWith(QLatin1Char('#')) || t.startsWith(QLatin1Char(';'))) {
                    if (deferCurrentSec) {
                        curDeferredSecLines.append(rawLn);
                    } else if (!lines->contains(rawLn)) {
                        lines->append(rawLn);
                    }
                    ++applied;
                    continue;
                }
                QString k, v;
                if (parseKeyValueLine(rawLn, &k, &v, nullptr, nullptr)) {
                    if (deferCurrentSec) {
                        curDeferredSecLines.append(QStringLiteral("%1=%2").arg(k, v));
                    } else {
                        upsertIniKeyInLines(lines, curSec, k, v);
                    }
                    ++applied;
                } else {
                    if (deferCurrentSec)
                        curDeferredSecLines.append(rawLn);
                    else
                        lines->append(rawLn);
                    ++applied;
                }
            }
            flushDeferredSec();
        } else {
            const QString joinedAll = lines->join(QLatin1Char('\n'));
            if (!joinedAll.contains(expanded.trimmed())) {
                if (customPlacement) {
                    if (!deferredNewItemBlocks.isEmpty())
                        deferredNewItemBlocks.append(QString());
                    deferredNewItemBlocks.append(blockLines);
                } else {
                    if (!lines->isEmpty() && !lines->last().trimmed().isEmpty())
                        lines->append(QString());
                    for (const QString &rawLn : blockLines)
                        lines->append(rawLn);
                }
                ++applied;
            }
        }
    }

    // 3. 将需要置顶或插入到 [anchor] 前的新节成批写入准确位置
    if (!deferredNewItemBlocks.isEmpty()) {
        int insertAt = 0;
        if (opt.pos == QStringLiteral("before") || opt.pos == QStringLiteral("replace_before")) {
            const int anchorIdx = findSectionHeaderLine(*lines, opt.anchor);
            insertAt = (anchorIdx >= 0) ? anchorIdx : 0;
        } else if (opt.pos == QStringLiteral("top")) {
            insertAt = 0;
        }
        // 在插入块与后续原有内容之间补 1 个空行，保持 INI 整洁
        QStringList toInsert = deferredNewItemBlocks;
        if (insertAt < lines->size() && !lines->at(insertAt).trimmed().isEmpty())
            toInsert.append(QString());
        if (insertAt > 0 && !lines->at(insertAt - 1).trimmed().isEmpty())
            toInsert.prepend(QString());
        for (int i = 0; i < toInsert.size(); ++i)
            lines->insert(insertAt + i, toInsert.at(i));
    }

    if (outAppliedOps)
        *outAppliedOps = applied;
    return true;
}

} // namespace

QString renderBatchTemplatePreview(const QString &sectionOptions,
                                   const QString &itemsSpec,
                                   const QString &templateText,
                                   const QString &lastExtractDir,
                                   const QVector<PlanVariable> &planVars)
{
    const QString expSec = expandPlanVariables(sectionOptions, lastExtractDir, planVars);
    const QString expItems = expandPlanVariables(itemsSpec, lastExtractDir, planVars);
    const QString expTpl = expandPlanVariables(templateText, lastExtractDir, planVars);
    QStringList lines;
    QString err;
    if (!applyBatchTemplateToLines(&lines, expSec, expItems, expTpl, nullptr, &err))
        return QStringLiteral("（%1）").arg(err);
    return lines.join(QLatin1Char('\n'));
}

ConfigPreviewResult previewConfigModification(const QString &targetFilePath,
                                              const QVector<ConfigModifyRule> &rules,
                                              const QString &lastExtractDir,
                                              const QVector<PlanVariable> &planVars,
                                              const QString &runAsUser,
                                              const QString &runAsPassword,
                                              const QString &encoding)
{
    ConfigPreviewResult res;
    const QString resolvedPath = resolveStepPath(targetFilePath, lastExtractDir, planVars);
    QString rawText;
    if (!readFileTextMaybePrivileged(resolvedPath, runAsUser, runAsPassword, &rawText, &res.error,
                                     encoding, &res.beforeBytes, &res.detectedEncoding)) {
        return res;
    }
    res.beforeText = rawText;

    const QString lineEnding = rawText.contains(QStringLiteral("\r\n"))
        ? QStringLiteral("\r\n")
        : QStringLiteral("\n");
    const bool hadTrailingNewline = rawText.endsWith(QLatin1Char('\n'));

    QString workText = rawText;
    workText.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    QStringList lines = workText.split(QLatin1Char('\n'));
    if (hadTrailingNewline && !lines.isEmpty() && lines.last().isEmpty())
        lines.removeLast();

    for (int ri = 0; ri < rules.size(); ++ri) {
        const ConfigModifyRule &rule = rules.at(ri);
        if (!rule.enabled)
            continue;
        const QString expandedVal = expandPlanVariables(rule.value, lastExtractDir, planVars);
        const QString expandedSec = expandPlanVariables(rule.section.trimmed(), lastExtractDir, planVars);
        const QString expandedKey = expandPlanVariables(rule.key.trimmed(), lastExtractDir, planVars);
        const QString expandedComment = formatCommentLine(expandPlanVariables(rule.comment, lastExtractDir, planVars));

        // 批量模板生成（按清单数据 + 顺序自增序号展开，支持 INI 按节合并写入或纯文本块追加）
        if (rule.format == ConfigFileFormat::BatchTemplate) {
            if (!expandedComment.isEmpty()
                && (lines.isEmpty() || lines.last().trimmed() != expandedComment)) {
                lines.append(expandedComment);
            }
            int ops = 0;
            QString bErr;
            if (!applyBatchTemplateToLines(&lines, expandedSec, expandedKey, expandedVal, &ops, &bErr)) {
                res.error = QStringLiteral("规则 #%1 %2").arg(ri + 1).arg(bErr);
                return res;
            }
            res.appliedRuleCount += qMax(1, ops);
            const QVector<QStringList> items = parseBatchTemplateItems(expandedKey);
            res.changeDetails.append(QStringLiteral("批量模板生成：共展开 %1 项（写入 %2 行/项）")
                                         .arg(items.size())
                                         .arg(ops));
            continue;
        }

        // 多层级 XML 节点 / 属性修改（支持 XPath 风格路径、属性条件 [id="x"]、序号 [2]、节点文本与 @属性、注释节点）
        if (rule.format == ConfigFileFormat::Xml) {
            QString curXmlText = lines.join(QLatin1Char('\n'));
            XmlDocumentInfo doc;
            if (!parseXmlDocument(curXmlText, &doc, &res.error))
                return res;

            QVector<XmlPathSegment> segs;
            if (!parseXmlPathSegments(expandedSec, &segs, &res.error))
                return res;

            if (rule.action == ConfigModifyAction::InsertComment) {
                const QString cText = expandedVal.trimmed();
                if (cText.isEmpty()) {
                    res.error = QStringLiteral("规则 #%1 XML 注释内容不能为空").arg(ri + 1);
                    return res;
                }
                XmlDomNode *targetParent = segs.isEmpty() ? &doc.root : findOrCreateXmlNode(&doc.root, segs, true);
                bool existsAlready = false;
                for (const XmlDomNode &ch : targetParent->children) {
                    if (ch.kind == XmlDomNode::Kind::Comment && ch.text.trimmed() == cText) {
                        existsAlready = true;
                        break;
                    }
                }
                if (!existsAlready) {
                    XmlDomNode cm;
                    cm.kind = XmlDomNode::Kind::Comment;
                    cm.text = QLatin1Char(' ') + cText + QLatin1Char(' ');
                    targetParent->children.append(cm);
                    ++res.appliedRuleCount;
                    res.changeDetails.append(QStringLiteral("XML 插入注释：<!-- %1 -->").arg(cText));
                }
            } else {
                if (segs.isEmpty()) {
                    res.error = QStringLiteral("规则 #%1 XML 节点路径不能为空（例如 Server/Service/Connector）").arg(ri + 1);
                    return res;
                }
                const QString attrName = normalizeXmlAttrName(expandedKey);
                XmlDomNode *parentNode = nullptr;
                int childIdx = -1;
                const bool createIfMissing = (rule.action == ConfigModifyAction::SetOrAdd);
                XmlDomNode *node = findOrCreateXmlNode(&doc.root, segs, createIfMissing, &parentNode, &childIdx);

                if (rule.action == ConfigModifyAction::DeleteKey) {
                    if (node) {
                        if (!attrName.isEmpty()) {
                            if (node->removeAttr(attrName)) {
                                ++res.appliedRuleCount;
                                res.changeDetails.append(QStringLiteral("XML 删除属性：%1/@%2").arg(expandedSec, attrName));
                            }
                        } else if (parentNode && childIdx >= 0 && childIdx < parentNode->children.size()) {
                            parentNode->children.removeAt(childIdx);
                            ++res.appliedRuleCount;
                            res.changeDetails.append(QStringLiteral("XML 删除节点：%1").arg(expandedSec));
                        }
                    }
                } else if (!node) {
                    res.error = QStringLiteral("规则 #%1 未找到 XML 节点（仅修改模式）：%2").arg(ri + 1).arg(expandedSec);
                    return res;
                } else {
                    // 可选在目标节点上方插入 XML 注释 <!-- ... -->
                    const QString rawCmt = expandPlanVariables(rule.comment, lastExtractDir, planVars).trimmed();
                    if (!rawCmt.isEmpty() && parentNode && childIdx >= 0) {
                        const bool prevSame = (childIdx > 0
                                               && parentNode->children.at(childIdx - 1).kind == XmlDomNode::Kind::Comment
                                               && parentNode->children.at(childIdx - 1).text.trimmed() == rawCmt);
                        if (!prevSame) {
                            XmlDomNode cm;
                            cm.kind = XmlDomNode::Kind::Comment;
                            cm.text = QLatin1Char(' ') + rawCmt + QLatin1Char(' ');
                            parentNode->children.insert(childIdx, cm);
                            node = &parentNode->children[childIdx + 1];
                        }
                    }
                    if (!attrName.isEmpty()) {
                        bool existed = false;
                        const QString oldVal = node->attrValue(attrName, &existed);
                        if (!existed && rule.action == ConfigModifyAction::UpdateOnly) {
                            res.error = QStringLiteral("规则 #%1 XML 节点 %2 不存在属性 @%3（仅修改模式）")
                                            .arg(ri + 1).arg(expandedSec, attrName);
                            return res;
                        }
                        node->setAttr(attrName, expandedVal);
                        ++res.appliedRuleCount;
                        res.changeDetails.append(QStringLiteral("XML %1 %2/@%3：%4 → %5")
                                                     .arg(existed ? QStringLiteral("修改") : QStringLiteral("新增"),
                                                          expandedSec, attrName,
                                                          existed ? oldVal : QStringLiteral("<无>"), expandedVal));
                    } else {
                        const QString oldVal = node->leafText();
                        node->setLeafText(expandedVal);
                        ++res.appliedRuleCount;
                        res.changeDetails.append(QStringLiteral("XML 修改 %1：%2 → %3")
                                                     .arg(expandedSec, oldVal.isEmpty() ? QStringLiteral("<空>") : oldVal, expandedVal));
                    }
                }
            }

            QString updatedXml = serializeXmlDocument(doc, QStringLiteral("\n"));
            if (updatedXml.endsWith(QLatin1Char('\n')))
                updatedXml.chop(1);
            lines = updatedXml.split(QLatin1Char('\n'));
            continue;
        }

        // 独立注释行插入（幂等不重复插入；INI 格式可指定插入到对应 [Section] 下方）
        if (rule.action == ConfigModifyAction::InsertComment) {
            const QString cLine = formatCommentLine(expandedVal);
            if (cLine.isEmpty()) {
                res.error = QStringLiteral("规则 #%1 注释内容不能为空").arg(ri + 1);
                return res;
            }
            bool existsAlready = false;
            for (const QString &ln : lines) {
                if (ln.trimmed() == cLine) {
                    existsAlready = true;
                    break;
                }
            }
            if (!existsAlready) {
                if (rule.format == ConfigFileFormat::Ini && !expandedSec.isEmpty()) {
                    int secHeaderLine = -1;
                    int secLastContentLine = -1;
                    QString curSec;
                    for (int i = 0; i < lines.size(); ++i) {
                        QString sec;
                        if (parseIniSectionHeader(lines.at(i).trimmed(), &sec)) {
                            curSec = sec;
                            if (curSec == expandedSec) {
                                secHeaderLine = i;
                                secLastContentLine = i;
                            }
                            continue;
                        }
                        if (curSec == expandedSec && !lines.at(i).trimmed().isEmpty())
                            secLastContentLine = i;
                    }
                    if (secHeaderLine >= 0) {
                        lines.insert(secLastContentLine + 1, cLine);
                    } else {
                        if (!lines.isEmpty() && !lines.last().trimmed().isEmpty())
                            lines.append(QString());
                        lines.append(QStringLiteral("[%1]").arg(expandedSec));
                        lines.append(cLine);
                    }
                } else {
                    lines.append(cLine);
                }
                ++res.appliedRuleCount;
                res.changeDetails.append(QStringLiteral("插入注释行：%1").arg(cLine));
            }
            continue;
        }

        // /etc/hosts 及同类 TAB/空白分隔映射（左侧 IP + TAB + 右侧主机名）
        if (rule.format == ConfigFileFormat::HostsMapping) {
            if (expandedKey.isEmpty()) {
                res.error = QStringLiteral("规则 #%1 主机名不能为空").arg(ri + 1);
                return res;
            }
            if (rule.action != ConfigModifyAction::DeleteKey && expandedVal.isEmpty()) {
                res.error = QStringLiteral("规则 #%1 IP 地址不能为空").arg(ri + 1);
                return res;
            }
            const QString sep = (rule.section == QStringLiteral(" ")) ? QStringLiteral(" ") : QStringLiteral("\t");
            int foundLine = -1;
            QString foundIp;
            QStringList foundHosts;
            QString foundSep;
            QString foundComment;
            for (int i = 0; i < lines.size(); ++i) {
                QString ip, sp, cmt;
                QStringList hosts;
                if (parseHostsLine(lines.at(i), &ip, &hosts, &sp, &cmt) && hosts.contains(expandedKey)) {
                    foundLine = i;
                    foundIp = ip;
                    foundHosts = hosts;
                    foundSep = sp;
                    foundComment = cmt;
                    break;
                }
            }
            if (rule.action == ConfigModifyAction::DeleteKey) {
                if (foundLine >= 0) {
                    foundHosts.removeAll(expandedKey);
                    if (foundHosts.isEmpty()) {
                        lines.removeAt(foundLine);
                    } else {
                        const QString tail = foundComment.isEmpty() ? QString() : (QStringLiteral(" ") + foundComment.trimmed());
                        lines[foundLine] = foundIp + (foundSep.isEmpty() ? sep : foundSep) + foundHosts.join(QLatin1Char(' ')) + tail;
                    }
                    ++res.appliedRuleCount;
                    res.changeDetails.append(QStringLiteral("删除 hosts 映射：%1").arg(expandedKey));
                }
            } else if (foundLine >= 0) {
                const QString tail = foundComment.isEmpty() ? QString() : (QStringLiteral(" ") + foundComment.trimmed());
                lines[foundLine] = expandedVal + (foundSep.isEmpty() ? sep : foundSep) + foundHosts.join(QLatin1Char(' ')) + tail;
                if (!expandedComment.isEmpty()
                    && (foundLine == 0 || lines.at(foundLine - 1).trimmed() != expandedComment)) {
                    lines.insert(foundLine, expandedComment);
                }
                ++res.appliedRuleCount;
                res.changeDetails.append(QStringLiteral("修改 hosts：%1 (%2 → %3)").arg(expandedKey, foundIp, expandedVal));
            } else if (rule.action == ConfigModifyAction::UpdateOnly) {
                res.error = QStringLiteral("规则 #%1 hosts 中未找到主机名（仅修改模式）：%2").arg(ri + 1).arg(expandedKey);
                return res;
            } else {
                if (!expandedComment.isEmpty()
                    && (lines.isEmpty() || lines.last().trimmed() != expandedComment)) {
                    lines.append(expandedComment);
                }
                lines.append(expandedVal + sep + expandedKey);
                ++res.appliedRuleCount;
                res.changeDetails.append(QStringLiteral("新增 hosts：%1<TAB>%2").arg(expandedVal, expandedKey));
            }
            continue;
        }

        if (rule.format == ConfigFileFormat::Ini || rule.format == ConfigFileFormat::KeyValue) {
            if (expandedKey.isEmpty()) {
                res.error = QStringLiteral("规则 #%1 键名不能为空").arg(ri + 1);
                return res;
            }
            const bool checkSection = (rule.format == ConfigFileFormat::Ini && !expandedSec.isEmpty());
            QString curSec;
            int foundLine = -1;
            int secHeaderLine = -1;
            int secLastContentLine = -1;
            for (int i = 0; i < lines.size(); ++i) {
                const QString trimmed = lines.at(i).trimmed();
                QString sec;
                if (rule.format == ConfigFileFormat::Ini && parseIniSectionHeader(trimmed, &sec)) {
                    curSec = sec;
                    if (checkSection && curSec == expandedSec) {
                        secHeaderLine = i;
                        secLastContentLine = i;
                    }
                    continue;
                }
                if (checkSection && curSec == expandedSec && !trimmed.isEmpty())
                    secLastContentLine = i;
                if (checkSection && curSec != expandedSec)
                    continue;
                QString k, v, prefix, suffix;
                if (parseKeyValueLine(lines.at(i), &k, &v, &prefix, &suffix) && k == expandedKey) {
                    foundLine = i;
                    break;
                }
            }

            if (rule.action == ConfigModifyAction::DeleteKey) {
                if (foundLine >= 0) {
                    lines.removeAt(foundLine);
                    ++res.appliedRuleCount;
                    res.changeDetails.append(QStringLiteral("删除 %1%2")
                                                 .arg(checkSection ? QStringLiteral("[%1] ").arg(expandedSec) : QString(),
                                                      expandedKey));
                }
            } else if (foundLine >= 0) {
                QString k, oldV, prefix, suffix;
                parseKeyValueLine(lines.at(foundLine), &k, &oldV, &prefix, &suffix);
                lines[foundLine] = prefix + expandedVal + suffix;
                if (!expandedComment.isEmpty()
                    && (foundLine == 0 || lines.at(foundLine - 1).trimmed() != expandedComment)) {
                    lines.insert(foundLine, expandedComment);
                }
                ++res.appliedRuleCount;
                res.changeDetails.append(QStringLiteral("修改 %1%2：%3 → %4")
                                             .arg(checkSection ? QStringLiteral("[%1] ").arg(expandedSec) : QString(),
                                                  expandedKey, oldV, expandedVal));
            } else if (rule.action == ConfigModifyAction::UpdateOnly) {
                res.error = QStringLiteral("规则 #%1 目标项不存在（仅修改模式）：%2%3")
                                .arg(ri + 1)
                                .arg(checkSection ? QStringLiteral("[%1] ").arg(expandedSec) : QString(), expandedKey);
                return res;
            } else {
                // SetOrAdd：不存在则新增（默认紧密格式 key=value，避免破坏 .conf/.env 等配置解析）
                const QString newLine = QStringLiteral("%1=%2").arg(expandedKey, expandedVal);
                if (checkSection) {
                    if (secHeaderLine >= 0) {
                        int insertPos = secLastContentLine + 1;
                        if (!expandedComment.isEmpty()
                            && (insertPos == 0 || lines.at(insertPos - 1).trimmed() != expandedComment)) {
                            lines.insert(insertPos++, expandedComment);
                        }
                        lines.insert(insertPos, newLine);
                    } else {
                        if (!lines.isEmpty() && !lines.last().trimmed().isEmpty())
                            lines.append(QString());
                        lines.append(QStringLiteral("[%1]").arg(expandedSec));
                        if (!expandedComment.isEmpty())
                            lines.append(expandedComment);
                        lines.append(newLine);
                    }
                } else {
                    if (!expandedComment.isEmpty()
                        && (lines.isEmpty() || lines.last().trimmed() != expandedComment)) {
                        lines.append(expandedComment);
                    }
                    lines.append(newLine);
                }
                ++res.appliedRuleCount;
                res.changeDetails.append(QStringLiteral("新增 %1%2=%3")
                                             .arg(checkSection ? QStringLiteral("[%1] ").arg(expandedSec) : QString(),
                                                  expandedKey, expandedVal));
            }
        } else if (rule.format == ConfigFileFormat::TextReplace) {
            if (expandedSec.isEmpty()) {
                res.error = QStringLiteral("规则 #%1 文本查找内容不能为空").arg(ri + 1);
                return res;
            }
            QString joined = lines.join(QLatin1Char('\n'));
            const int cnt = joined.count(expandedSec);
            if (cnt == 0 && rule.action == ConfigModifyAction::UpdateOnly) {
                res.error = QStringLiteral("规则 #%1 未找到待替换文本：%2").arg(ri + 1).arg(expandedSec);
                return res;
            }
            if (cnt > 0) {
                const QString rep = (rule.action == ConfigModifyAction::DeleteKey) ? QString() : expandedVal;
                joined.replace(expandedSec, rep);
                lines = joined.split(QLatin1Char('\n'));
                ++res.appliedRuleCount;
                res.changeDetails.append(QStringLiteral("文本替换 %1 处：%2 → %3")
                                             .arg(cnt).arg(expandedSec, rep));
            }
        } else if (rule.format == ConfigFileFormat::RegexReplace) {
            if (expandedSec.isEmpty()) {
                res.error = QStringLiteral("规则 #%1 正则表达式不能为空").arg(ri + 1);
                return res;
            }
            const QRegularExpression re(expandedSec);
            if (!re.isValid()) {
                res.error = QStringLiteral("规则 #%1 正则语法无效：%2").arg(ri + 1).arg(re.errorString());
                return res;
            }
            QString joined = lines.join(QLatin1Char('\n'));
            const bool matched = re.match(joined).hasMatch();
            if (!matched && rule.action == ConfigModifyAction::UpdateOnly) {
                res.error = QStringLiteral("规则 #%1 正则未匹配到内容：%2").arg(ri + 1).arg(expandedSec);
                return res;
            }
            if (matched) {
                const QString rep = (rule.action == ConfigModifyAction::DeleteKey) ? QString() : expandedVal;
                joined.replace(re, rep);
                lines = joined.split(QLatin1Char('\n'));
                ++res.appliedRuleCount;
                res.changeDetails.append(QStringLiteral("正则替换：%1 → %2").arg(expandedSec, rep));
            }
        }
    }

    res.afterText = lines.join(lineEnding);
    if (hadTrailingNewline)
        res.afterText.append(lineEnding);
    const QString writeEnc = encoding.trimmed().isEmpty() ? res.detectedEncoding : encoding.trimmed();
    res.afterBytes = encodeTextWithEncoding(res.afterText, writeEnc);
    res.ok = true;
    return res;
}

QString resolveFileCopyTarget(const QString &srcFile, const QString &dstPath)
{
    const QString trimmedDst = dstPath.trimmed();
    const QFileInfo dstFi(trimmedDst);
    if (trimmedDst.endsWith(QLatin1Char('/')) || dstFi.isDir())
        return QDir(trimmedDst).filePath(QFileInfo(srcFile).fileName());
    return trimmedDst;
}

QVector<DeployPlan> loadDeployPlans(const QString &dataDir)
{
    QVector<DeployPlan> plans;
    QFile f(plansFilePath(dataDir));
    if (!f.exists() || !f.open(QIODevice::ReadOnly))
        return plans;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject())
        return plans;
    const QJsonArray arr = doc.object().value(QStringLiteral("plans")).toArray();
    for (const QJsonValue &v : arr) {
        if (v.isObject())
            plans.append(planFromJson(v.toObject()));
    }
    return plans;
}

bool saveDeployPlans(const QString &dataDir, const QVector<DeployPlan> &plans, QString *error)
{
    const QString path = plansFilePath(dataDir);
    const QFileInfo fi(path);
    if (!fi.dir().exists() && !fi.dir().mkpath(QStringLiteral("."))) {
        if (error)
            *error = QStringLiteral("无法创建配置目录：%1").arg(fi.dir().absolutePath());
        return false;
    }

    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    QJsonArray arr;
    for (const DeployPlan &p : plans)
        arr.append(planToJson(p));
    root.insert(QStringLiteral("plans"), arr);

    QSaveFile sf(path);
    if (!sf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error)
            *error = QStringLiteral("无法写入部署方案文件：%1").arg(sf.errorString());
        return false;
    }
    sf.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!sf.commit()) {
        if (error)
            *error = QStringLiteral("提交保存部署方案失败：%1").arg(sf.errorString());
        return false;
    }
    QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    return true;
}

bool exportPlanToFile(const DeployPlan &plan, const QString &filePath, QString *error)
{
    QSaveFile sf(filePath);
    if (!sf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error)
            *error = QStringLiteral("无法导出方案文件：%1").arg(sf.errorString());
        return false;
    }
    sf.write(QJsonDocument(planToJson(plan)).toJson(QJsonDocument::Indented));
    if (!sf.commit()) {
        if (error)
            *error = QStringLiteral("写入导出文件失败：%1").arg(sf.errorString());
        return false;
    }
    return true;
}

bool importPlanFromFile(const QString &filePath, DeployPlan *outPlan, QString *error)
{
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QStringLiteral("无法读取方案文件：%1").arg(f.errorString());
        return false;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject()) {
        if (error)
            *error = QStringLiteral("方案文件 JSON 格式无效");
        return false;
    }
    if (outPlan) {
        *outPlan = planFromJson(doc.object());
        outPlan->id = QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
    }
    return true;
}

QString computeDigestOrLink(const QString &path, qint64 *outSize, bool *ok)
{
    const QFileInfo fi(path);
    if (fi.isSymLink()) {
        if (outSize)
            *outSize = fi.symLinkTarget().toUtf8().size();
        if (ok)
            *ok = true;
        return QStringLiteral("symlink:%1").arg(fi.symLinkTarget());
    }
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (outSize)
            *outSize = 0;
        if (ok)
            *ok = false;
        return {};
    }
    if (outSize)
        *outSize = f.size();
    QCryptographicHash hash(QCryptographicHash::Md5);
    char buf[65536];
    while (!f.atEnd()) {
        const qint64 n = f.read(buf, sizeof(buf));
        if (n < 0) {
            if (ok)
                *ok = false;
            return {};
        }
        if (n > 0)
            hash.addData(buf, static_cast<int>(n));
    }
    if (ok)
        *ok = true;
    return QString::fromLatin1(hash.result().toHex());
}

bool listArchiveEntries(const QString &archivePath, QStringList *entries, QString *error,
                        const std::function<bool()> &isCanceled)
{
    if (!QFileInfo::exists(archivePath)) {
        if (error)
            *error = QStringLiteral("压缩包不存在：%1").arg(archivePath);
        return false;
    }

    QByteArray stdOut;
    QByteArray stdErr;
    bool canceled = false;
    const bool ok = isZipArchive(archivePath)
        ? runProcessWithCancel(QStringLiteral("unzip"), {QStringLiteral("-Z1"), archivePath},
                               isCanceled, &stdOut, &stdErr, &canceled, error)
        : runProcessWithCancel(QStringLiteral("tar"), {QStringLiteral("-tf"), archivePath},
                               isCanceled, &stdOut, &stdErr, &canceled, error);
    if (!ok)
        return false;

    const QStringList lines = QString::fromLocal8Bit(stdOut).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    QStringList out;
    for (QString line : lines) {
        line = line.trimmed();
        if (line.isEmpty() || line.endsWith(QLatin1Char('/')))
            continue;
        while (line.startsWith(QStringLiteral("./")))
            line.remove(0, 2);
        if (!isSafeRelativeArchiveEntry(line)) {
            if (error)
                *error = QStringLiteral("压缩包存在不安全路径（路径穿越拦截）：%1").arg(line);
            return false;
        }
        out.append(QDir::cleanPath(line));
    }
    // 对 tar 与 zip 包均检测符号链接逃逸（Symlink Zip-Slip）：允许包内合法相对软链（如 lib.so -> lib.so.1），
    // 拦截指向绝对路径或通过 ../ 逃出解压根目录的恶意软链。
    auto checkSymlinkSafe = [&](const QString &rawLinkPath, const QString &target) -> bool {
        QString linkPath = rawLinkPath;
        while (linkPath.startsWith(QStringLiteral("./")))
            linkPath.remove(0, 2);
        if (target.startsWith(QLatin1Char('/')) || target.startsWith(QLatin1Char('\\'))) {
            if (error)
                *error = QStringLiteral("压缩包存在指向绝对路径的不安全符号链接：%1 -> %2").arg(linkPath, target);
            return false;
        }
        const QString parentDir = QFileInfo(linkPath).path();
        const QString combined = (parentDir.isEmpty() || parentDir == QLatin1String("."))
                                     ? target
                                     : (parentDir + QLatin1Char('/') + target);
        const QString cleaned = QDir::cleanPath(combined);
        if (cleaned == QLatin1String("..") || cleaned.startsWith(QStringLiteral("../"))
            || cleaned.startsWith(QLatin1Char('/'))) {
            if (error)
                *error = QStringLiteral("压缩包存在越界符号链接（路径逃逸拦截）：%1 -> %2").arg(linkPath, target);
            return false;
        }
        return true;
    };

    if (isZipArchive(archivePath)) {
        QByteArray ziOut, ziErr;
        bool ziCanceled = false;
        if (runProcessWithCancel(QStringLiteral("unzip"), {QStringLiteral("-Z"), archivePath},
                                 isCanceled, &ziOut, &ziErr, &ziCanceled, nullptr)) {
            const QStringList ziLines = QString::fromLocal8Bit(ziOut).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
            for (const QString &ziLine : ziLines) {
                if (!ziLine.startsWith(QLatin1Char('l')))
                    continue;
                // Info-ZIP `unzip -Z` 固定前 8 列为元数据，第 9 列起为条目路径（支持路径中含空格）
                int col = 0;
                int pos = 0;
                const int n = ziLine.size();
                while (pos < n && col < 8) {
                    while (pos < n && ziLine.at(pos).isSpace())
                        ++pos;
                    while (pos < n && !ziLine.at(pos).isSpace())
                        ++pos;
                    ++col;
                }
                while (pos < n && ziLine.at(pos).isSpace())
                    ++pos;
                const QString linkPath = ziLine.mid(pos).trimmed();
                if (linkPath.isEmpty())
                    continue;
                QByteArray targetBytes, targetErr;
                bool targetCanceled = false;
                if (!runProcessWithCancel(QStringLiteral("unzip"),
                                          {QStringLiteral("-p"), archivePath, linkPath},
                                          isCanceled, &targetBytes, &targetErr, &targetCanceled, nullptr)) {
                    if (error)
                        *error = QStringLiteral("无法校验 ZIP 符号链接目标，已拒绝解压：%1").arg(linkPath);
                    return false;
                }
                const QString target = QString::fromLocal8Bit(targetBytes).trimmed();
                if (!checkSymlinkSafe(linkPath, target))
                    return false;
            }
        }
    } else {
        QByteArray tvOut, tvErr;
        bool tvCanceled = false;
        if (runProcessWithCancel(QStringLiteral("tar"), {QStringLiteral("-tvf"), archivePath},
                                 isCanceled, &tvOut, &tvErr, &tvCanceled, nullptr)) {
            const QStringList tvLines = QString::fromLocal8Bit(tvOut).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
            for (const QString &tvLine : tvLines) {
                if (!tvLine.startsWith(QLatin1Char('l')))
                    continue;
                const int arrow = tvLine.indexOf(QStringLiteral(" -> "));
                if (arrow < 0)
                    continue;
                const QString target = tvLine.mid(arrow + 4).trimmed();
                const QString leftPart = tvLine.left(arrow).trimmed();
                const int lastSp = leftPart.lastIndexOf(QLatin1Char(' '));
                const QString linkPath = lastSp >= 0 ? leftPart.mid(lastSp + 1) : leftPart;
                if (!checkSymlinkSafe(linkPath, target))
                    return false;
            }
        }
    }

    std::sort(out.begin(), out.end());
    out.removeDuplicates();
    if (entries)
        *entries = out;
    return true;
}

namespace {
struct CachedInspectEntry
{
    qint64 size = -1;
    qint64 mtimeMs = -1;
    ArchiveInspectResult result;
};

QMutex &archiveCacheMutex()
{
    static QMutex m;
    return m;
}

QHash<QString, CachedInspectEntry> &archiveCacheMap()
{
    static QHash<QString, CachedInspectEntry> map;
    return map;
}
} // namespace

bool tryGetCachedArchiveLayout(const QString &archivePath, ArchiveInspectResult *out)
{
    const QFileInfo fi(archivePath);
    if (!fi.exists())
        return false;
    const QString cacheKey = fi.canonicalFilePath();
    QMutexLocker lock(&archiveCacheMutex());
    const auto &cache = archiveCacheMap();
    auto it = cache.constFind(cacheKey);
    if (it != cache.constEnd()
        && it->size == fi.size()
        && it->mtimeMs == fi.lastModified().toMSecsSinceEpoch()) {
        if (out)
            *out = it->result;
        return true;
    }
    return false;
}

ArchiveInspectResult inspectArchiveLayout(const QString &archivePath,
                                          const std::function<bool()> &isCanceled)
{
    ArchiveInspectResult cached;
    if (tryGetCachedArchiveLayout(archivePath, &cached))
        return cached;

    ArchiveInspectResult res;
    QStringList entries;
    if (!listArchiveEntries(archivePath, &entries, &res.error, isCanceled))
        return res;

    res.ok = true;
    res.fileCount = entries.size();
    res.allFiles = entries;

    QSet<QString> topDirs;
    QSet<QString> subDirs;
    QSet<QString> topFiles;
    for (const QString &rel : entries) {
        const QStringList parts = rel.split(QLatin1Char('/'), Qt::SkipEmptyParts);
        if (parts.isEmpty())
            continue;
        if (parts.size() == 1) {
            topFiles.insert(parts.at(0));
        } else {
            topDirs.insert(parts.at(0));
            QString acc;
            for (int i = 0; i < parts.size() - 1; ++i) {
                acc = acc.isEmpty() ? parts.at(i) : (acc + QLatin1Char('/') + parts.at(i));
                subDirs.insert(acc);
            }
        }
    }

    res.topLevelDirs = topDirs.values();
    res.allSubDirs = subDirs.values();
    res.topLevelFiles = topFiles.values();
    std::sort(res.topLevelDirs.begin(), res.topLevelDirs.end());
    std::sort(res.allSubDirs.begin(), res.allSubDirs.end());
    std::sort(res.topLevelFiles.begin(), res.topLevelFiles.end());

    const QFileInfo fi(archivePath);
    if (fi.exists()) {
        QMutexLocker lock(&archiveCacheMutex());
        auto &cache = archiveCacheMap();
        if (cache.size() >= 32)
            cache.clear();
        cache.insert(fi.canonicalFilePath(),
                     CachedInspectEntry{fi.size(), fi.lastModified().toMSecsSinceEpoch(), res});
    }
    return res;
}

bool isSafeCleanableDir(const QString &dirPath, QString *reason)
{
    const QString cleaned = QDir::cleanPath(dirPath.trimmed());
    if (cleaned.isEmpty() || cleaned == QLatin1String(".") || cleaned == QLatin1String("/")) {
        if (reason)
            *reason = QStringLiteral("拒绝清理空路径或根目录");
        return false;
    }

    const QString abs = QFileInfo(cleaned).absoluteFilePath();
    const QString home = QDir::cleanPath(QDir::homePath());
    if (abs == QLatin1String("/") || abs == home) {
        if (reason)
            *reason = QStringLiteral("拒绝清理系统根目录或用户主目录：%1").arg(abs);
        return false;
    }

    const QStringList parts = abs.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    if (parts.size() < 2) {
        if (reason)
            *reason = QStringLiteral("拒绝清理一级系统目录：%1").arg(abs);
        return false;
    }

    const QString top = parts.at(0);
    if (top == QLatin1String("usr") || top == QLatin1String("etc") || top == QLatin1String("bin")
        || top == QLatin1String("sbin") || top == QLatin1String("lib") || top == QLatin1String("lib64")
        || top == QLatin1String("boot") || top == QLatin1String("dev") || top == QLatin1String("proc")
        || top == QLatin1String("sys") || top == QLatin1String("root")) {
        if (reason)
            *reason = QStringLiteral("拒绝清理系统关键目录：%1").arg(abs);
        return false;
    }
    if (top == QLatin1String("home") && parts.size() <= 2) {
        if (reason)
            *reason = QStringLiteral("拒绝清理用户主目录：%1").arg(abs);
        return false;
    }
    return true;
}

QStringList preflightCheck(const DeployPlan &plan)
{
    QStringList issues;
    const QVector<FlattenedStep> flat = flattenPlanSteps(plan);
    if (flat.isEmpty()) {
        issues.append(QStringLiteral("当前部署方案尚未配置任何可执行的子流程步骤。"));
        return issues;
    }

    QSet<QString> definedVars;
    for (const PlanVariable &pv : plan.variables) {
        if (!pv.key.trimmed().isEmpty())
            definedVars.insert(pv.key.trimmed());
    }
    const QRegularExpression varRe(QStringLiteral(R"(\$\{([A-Za-z0-9_]+)\})"));
    auto checkUndefinedVars = [&](const QString &text, const QString &where) {
        auto it = varRe.globalMatch(text);
        while (it.hasNext()) {
            const QString key = it.next().captured(1);
            if (key != QLatin1String("EXTRACT_DIR") && !definedVars.contains(key))
                issues.append(QStringLiteral("%1：引用了未定义的方案变量 ${%2}").arg(where, key));
        }
    };

    QString simulatedExtractDir;
    bool hasEarlierExtract = false;
    for (const FlattenedStep &fs : flat) {
        if (!fs.effectiveEnabled)
            continue;
        const DeployStep &s = fs.step;
        const QString prefix = QStringLiteral("步骤 #%1 (%2)").arg(fs.hierarchyNo, s.name);
        if (s.type == StepType::ExecuteSql) {
            const DbConnectionProfile *prof = nullptr;
            for (const DbConnectionProfile &dp : plan.dbProfiles) {
                if (dp.id == s.dbProfileId) {
                    prof = &dp;
                    break;
                }
            }
            if (!prof) {
                issues.append(QStringLiteral("%1：尚未关联方案数据源（请在方案顶部配置“数据源”并在步骤中选择）").arg(prefix));
                continue;
            }
            int enabledScripts = 0;
            for (const SqlScriptItem &si : s.sqlScripts) {
                if (!si.enabled)
                    continue;
                ++enabledScripts;
                const bool usesExt = si.path.contains(QStringLiteral("${EXTRACT_DIR}"));
                const QString resolved = resolveStepPath(si.path, simulatedExtractDir, plan.variables);
                if ((!usesExt || !hasEarlierExtract) && !QFileInfo::exists(resolved)) {
                    issues.append(QStringLiteral("%1：脚本文件不存在：%2").arg(prefix, resolved));
                } else if (QFileInfo::exists(resolved)) {
                    const QStringList risks = scanSqlRiskWarnings(resolved);
                    for (const QString &rk : risks)
                        issues.append(QStringLiteral("%1 [高危提示] %2：%3").arg(prefix, QFileInfo(resolved).fileName(), rk));
                }
            }
            if (enabledScripts == 0)
                issues.append(QStringLiteral("%1：尚未添加任何启用的 SQL/Shell 脚本").arg(prefix));
            continue;
        }
        if (s.type != StepType::CreateDirectory && s.type != StepType::ModifyConfig
            && s.sourcePath.trimmed().isEmpty()) {
            issues.append(QStringLiteral("%1：源路径不能为空").arg(prefix));
            continue;
        }
        if (s.targetPath.trimmed().isEmpty()) {
            issues.append(QStringLiteral("%1：目标路径不能为空").arg(prefix));
            continue;
        }
        if (s.type == StepType::CreateDirectory)
            continue;
        if (s.type == StepType::ModifyConfig) {
            checkUndefinedVars(s.targetPath, prefix);
            const QString cfgTarget = resolveStepPath(s.targetPath, simulatedExtractDir, plan.variables);
            if (isCurrentSystemUser(s.runAsUser) && QFileInfo::exists(cfgTarget) && !isFileWritableByCurrentUser(cfgTarget)) {
                const QString owner = fileOwnerName(cfgTarget);
                issues.append(QStringLiteral("%1：目标配置文件当前用户无写权限（属主：%2），请在流程配置中将“执行用户”设为 %2")
                                  .arg(prefix, owner.isEmpty() ? QStringLiteral("root") : owner));
            }
            int enabledRules = 0;
            for (int ri = 0; ri < s.configRules.size(); ++ri) {
                const ConfigModifyRule &r = s.configRules.at(ri);
                if (!r.enabled)
                    continue;
                ++enabledRules;
                checkUndefinedVars(r.value, QStringLiteral("%1 规则 #%2").arg(prefix).arg(ri + 1));
                checkUndefinedVars(r.section, QStringLiteral("%1 规则 #%2").arg(prefix).arg(ri + 1));
                checkUndefinedVars(r.key, QStringLiteral("%1 规则 #%2").arg(prefix).arg(ri + 1));
                if (r.action == ConfigModifyAction::InsertComment) {
                    if (r.value.trimmed().isEmpty())
                        issues.append(QStringLiteral("%1：第 %2 条插入注释规则内容不能为空").arg(prefix).arg(ri + 1));
                } else if (r.format == ConfigFileFormat::BatchTemplate) {
                    if (parseBatchTemplateItems(r.key).isEmpty())
                        issues.append(QStringLiteral("%1：第 %2 条批量模板规则清单数据（A 列）不能为空").arg(prefix).arg(ri + 1));
                    if (r.value.trimmed().isEmpty())
                        issues.append(QStringLiteral("%1：第 %2 条批量模板规则模板内容（B 列）不能为空").arg(prefix).arg(ri + 1));
                } else if (r.format == ConfigFileFormat::Xml) {
                    if (r.section.trimmed().isEmpty()) {
                        issues.append(QStringLiteral("%1：第 %2 条 XML 规则节点路径不能为空").arg(prefix).arg(ri + 1));
                    } else {
                        QVector<XmlPathSegment> segs;
                        QString pErr;
                        if (!parseXmlPathSegments(r.section.trimmed(), &segs, &pErr))
                            issues.append(QStringLiteral("%1：第 %2 条 %3").arg(prefix).arg(ri + 1).arg(pErr));
                    }
                } else if (r.format == ConfigFileFormat::HostsMapping) {
                    if (r.key.trimmed().isEmpty())
                        issues.append(QStringLiteral("%1：第 %2 条 Hosts 规则主机名不能为空").arg(prefix).arg(ri + 1));
                    else if (r.action != ConfigModifyAction::DeleteKey && r.value.trimmed().isEmpty())
                        issues.append(QStringLiteral("%1：第 %2 条 Hosts 规则 IP 地址不能为空").arg(prefix).arg(ri + 1));
                } else if ((r.format == ConfigFileFormat::Ini || r.format == ConfigFileFormat::KeyValue)
                           && r.key.trimmed().isEmpty()) {
                    issues.append(QStringLiteral("%1：第 %2 条配置规则键名不能为空").arg(prefix).arg(ri + 1));
                } else if (r.format == ConfigFileFormat::RegexReplace) {
                    const QRegularExpression re(r.section.trimmed());
                    if (!re.isValid())
                        issues.append(QStringLiteral("%1：第 %2 条正则语法无效：%3").arg(prefix).arg(ri + 1).arg(re.errorString()));
                }
            }
            if (enabledRules == 0)
                issues.append(QStringLiteral("%1：尚未配置任何启用的修改规则").arg(prefix));
            continue;
        }

        const bool usesExtractVar = s.sourcePath.contains(QStringLiteral("${EXTRACT_DIR}"));
        const QString src = resolveStepPath(s.sourcePath, simulatedExtractDir);

        if (s.type == StepType::ExtractArchive) {
            if (!QFileInfo::exists(src)) {
                issues.append(QStringLiteral("%1：压缩包不存在：%2").arg(prefix, src));
            } else {
                QString listErr;
                QStringList entries;
                if (!listArchiveEntries(src, &entries, &listErr))
                    issues.append(QStringLiteral("%1：%2").arg(prefix, listErr));
            }
            simulatedExtractDir = resolveStepPath(s.targetPath, simulatedExtractDir);
            hasEarlierExtract = true;
        } else if (!usesExtractVar || !hasEarlierExtract) {
            if (s.type == StepType::CopyDirectory || s.type == StepType::MoveDirectory) {
                const QFileInfo fi(src);
                if (!fi.exists() || !fi.isDir())
                    issues.append(QStringLiteral("%1：源目录不存在：%2").arg(prefix, src));
            } else if (s.type == StepType::CopyFile) {
                const QFileInfo fi(src);
                if (!fi.exists() && !fi.isSymLink())
                    issues.append(QStringLiteral("%1：源文件不存在：%2").arg(prefix, src));
            }
        }
    }
    return issues;
}

StepExecutionRecord executeStep(
    const DeployStep &step,
    int flatStepIndex,
    const QString &lastExtractDir,
    const QString &backupRoot,
    const std::function<bool()> &isCanceled,
    const std::function<void(const QString &line)> &onLog,
    const QString &hierarchyNo,
    const QString &groupPath,
    const QString &topGroupName,
    bool effectiveEnabled,
    const QVector<PlanVariable> &planVars,
    const QVector<DbConnectionProfile> &dbProfiles)
{
    StepExecutionRecord rec;
    rec.stepIndex = flatStepIndex;
    rec.hierarchyNo = hierarchyNo.isEmpty() ? QString::number(flatStepIndex + 1) : hierarchyNo;
    rec.groupPath = groupPath;
    rec.topGroupName = topGroupName;
    rec.stepId = step.id;
    rec.stepName = step.name;
    rec.type = step.type;
    rec.runAsUser = step.runAsUser.trimmed();
    rec.runAsPassword = step.runAsPassword;
    rec.startTime = QDateTime::currentDateTime();

    auto log = [&](const QString &msg) {
        const QString line = QStringLiteral("[%1] %2")
                                 .arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")), msg);
        rec.logs.append(line);
        if (onLog)
            onLog(line);
    };

    if (!effectiveEnabled || !step.enabled) {
        rec.state = StepRunState::Skipped;
        rec.endTime = QDateTime::currentDateTime();
        rec.summary = QStringLiteral("步骤或所属流程组已禁用，跳过执行");
        log(rec.summary);
        return rec;
    }

    QElapsedTimer timer;
    timer.start();
    const QString src = resolveStepPath(step.sourcePath, lastExtractDir, planVars);
    const QString dst = resolveStepPath(step.targetPath, lastExtractDir, planVars);
    // 每个步骤独享子备份目录，确保多步骤先后覆盖同一文件时可逐层精准回退（LIFO）。
    const QString stepBackupRoot = backupRoot.isEmpty()
        ? QString()
        : QDir(backupRoot).filePath(QStringLiteral("step_%1").arg(flatStepIndex));
    const QString grpTag = groupPath.isEmpty() ? QString() : QStringLiteral(" [%1]").arg(groupPath);
    const bool usePrivileged = !isCurrentSystemUser(step.runAsUser);
    const QString userTag = usePrivileged
        ? QStringLiteral("（执行用户：%1）").arg(step.runAsUser.trimmed())
        : QString();
    log(QStringLiteral("开始执行 #%1%2 [%3] %4%5")
            .arg(rec.hierarchyNo, grpTag, stepTypeName(step.type), step.name, userTag));
    if (step.type != StepType::CreateDirectory && step.type != StepType::ModifyConfig
        && step.type != StepType::ExecuteSql) {
        log(QStringLiteral("源路径：%1").arg(src));
    }
    if (step.type != StepType::ExecuteSql)
        log(QStringLiteral("目标路径：%1").arg(dst));

    if (step.type == StepType::ExecuteSql) {
        const DbConnectionProfile *prof = nullptr;
        for (const DbConnectionProfile &dp : dbProfiles) {
            if (dp.id == step.dbProfileId) {
                prof = &dp;
                break;
            }
        }
        if (!prof) {
            rec.state = StepRunState::Failed;
            rec.errorMessage = QStringLiteral("未找到关联的数据源配置（ID: %1），请在方案顶部配置数据源").arg(step.dbProfileId);
            rec.summary = rec.errorMessage;
            log(QStringLiteral("失败：%1").arg(rec.errorMessage));
            rec.elapsedMs = timer.elapsed();
            rec.endTime = QDateTime::currentDateTime();
            return rec;
        }

        log(QStringLiteral("数据源：%1 [%2] (%3:%4/%5)")
                .arg(prof->name, dbEngineName(prof->engine),
                     expandPlanVariables(prof->host, lastExtractDir, planVars))
                .arg(prof->port)
                .arg(expandPlanVariables(prof->database, lastExtractDir, planVars)));

        int executed = 0;
        int failed = 0;
        for (int si = 0; si < step.sqlScripts.size(); ++si) {
            const SqlScriptItem &item = step.sqlScripts.at(si);
            if (!item.enabled)
                continue;
            if (isCanceled && isCanceled()) {
                rec.state = StepRunState::Canceled;
                rec.summary = QStringLiteral("数据库脚本执行已取消（已完成 %1 个）").arg(executed);
                log(rec.summary);
                rec.elapsedMs = timer.elapsed();
                rec.endTime = QDateTime::currentDateTime();
                return rec;
            }
            const QString scriptPath = resolveStepPath(item.path, lastExtractDir, planVars);
            const QStringList risks = scanSqlRiskWarnings(scriptPath);
            for (const QString &rk : risks)
                log(QStringLiteral("  [高危告警] %1：%2").arg(QFileInfo(scriptPath).fileName(), rk));
            log(QStringLiteral("  (%1/%2) 执行脚本：%3")
                    .arg(si + 1).arg(step.sqlScripts.size()).arg(QFileInfo(scriptPath).fileName()));

            QString outText;
            bool canceled = false;
            QString err;
            const bool ok = executeSingleDbScript(
                *prof, scriptPath, item.encoding, step.sqlExpandVars, step.sqlStopOnError,
                step.shellArgs, step.runAsUser, step.runAsPassword, lastExtractDir, planVars,
                isCanceled, &outText, &canceled, &err);
            if (!outText.isEmpty()) {
                const QStringList outLines = outText.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
                const int showN = qMin(6, outLines.size());
                for (int li = 0; li < showN; ++li)
                    log(QStringLiteral("    > %1").arg(outLines.at(li).trimmed()));
                if (outLines.size() > showN)
                    log(QStringLiteral("    > ... (共 %1 行输出)").arg(outLines.size()));
            }
            if (canceled) {
                rec.state = StepRunState::Canceled;
                rec.summary = QStringLiteral("数据库脚本执行已取消");
                log(rec.summary);
                rec.elapsedMs = timer.elapsed();
                rec.endTime = QDateTime::currentDateTime();
                return rec;
            }
            if (!ok) {
                ++failed;
                log(QStringLiteral("  失败：%1").arg(err));
                if (step.sqlStopOnError) {
                    rec.state = StepRunState::Failed;
                    rec.errorMessage = err;
                    rec.summary = QStringLiteral("脚本 %1 执行失败：%2").arg(QFileInfo(scriptPath).fileName(), err);
                    rec.filesProcessed = executed;
                    if (!step.sqlRollbackScript.trimmed().isEmpty()) {
                        rec.sqlRollbackScript = resolveStepPath(step.sqlRollbackScript, lastExtractDir, planVars);
                        rec.sqlRollbackProfile = *prof;
                        rec.sqlRollbackExpandVars = step.sqlExpandVars;
                        rec.sqlRollbackPlanVars = planVars;
                    }
                    rec.elapsedMs = timer.elapsed();
                    rec.endTime = QDateTime::currentDateTime();
                    return rec;
                }
            } else {
                ++executed;
            }
        }

        if (executed == 0 && failed == 0) {
            rec.state = StepRunState::Failed;
            rec.errorMessage = QStringLiteral("未配置任何启用的 SQL/Shell 脚本");
            rec.summary = rec.errorMessage;
        } else if (failed > 0) {
            rec.state = StepRunState::Failed;
            rec.errorMessage = QStringLiteral("共成功 %1 个、失败 %2 个脚本").arg(executed).arg(failed);
            rec.summary = rec.errorMessage;
        } else {
            rec.state = StepRunState::Success;
            rec.filesProcessed = executed;
            rec.summary = QStringLiteral("数据库脚本执行完成（共 %1 个脚本）").arg(executed);
            if (!step.sqlRollbackScript.trimmed().isEmpty()) {
                rec.sqlRollbackScript = resolveStepPath(step.sqlRollbackScript, lastExtractDir, planVars);
                rec.sqlRollbackProfile = *prof;
                rec.sqlRollbackExpandVars = step.sqlExpandVars;
                rec.sqlRollbackPlanVars = planVars;
            }
            log(rec.summary);
        }
        rec.elapsedMs = timer.elapsed();
        rec.endTime = QDateTime::currentDateTime();
        return rec;
    }

    if (step.type == StepType::ModifyConfig) {
        if (usePrivileged && step.runAsPassword.isEmpty()) {
            rec.state = StepRunState::Failed;
            rec.errorMessage = QStringLiteral("指定以用户 %1 执行，但未输入密码").arg(step.runAsUser.trimmed());
            rec.summary = rec.errorMessage;
            log(QStringLiteral("失败：%1").arg(rec.errorMessage));
            rec.elapsedMs = timer.elapsed();
            rec.endTime = QDateTime::currentDateTime();
            return rec;
        }
        const ConfigPreviewResult prev = previewConfigModification(
            dst, step.configRules, lastExtractDir, planVars,
            usePrivileged ? step.runAsUser.trimmed() : QString(),
            usePrivileged ? step.runAsPassword : QString(),
            step.configEncoding);
        if (!prev.ok) {
            rec.state = StepRunState::Failed;
            rec.errorMessage = prev.error;
            rec.summary = prev.error;
            log(QStringLiteral("失败：%1").arg(prev.error));
            rec.elapsedMs = timer.elapsed();
            rec.endTime = QDateTime::currentDateTime();
            return rec;
        }

        // 先备份原配置文件（特权 0600 文件直接将已读取的原文落盘备份，保证单步/全部回退零权限障碍）
        QString bakPath;
        QString err;
        if (usePrivileged && !stepBackupRoot.isEmpty()) {
            const QString relName = QStringLiteral("%1_%2")
                                        .arg(QFileInfo(dst).fileName(),
                                             QUuid::createUuid().toString(QUuid::WithoutBraces).left(6));
            QDir().mkpath(stepBackupRoot);
            bakPath = QDir(stepBackupRoot).filePath(relName);
            QFile bf(bakPath);
            if (!bf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                rec.state = StepRunState::Failed;
                rec.errorMessage = QStringLiteral("无法写入特权原文件备份：%1").arg(bakPath);
                rec.summary = rec.errorMessage;
                log(QStringLiteral("失败：%1").arg(rec.errorMessage));
                rec.elapsedMs = timer.elapsed();
                rec.endTime = QDateTime::currentDateTime();
                return rec;
            }
            bf.write(prev.beforeBytes);
            bf.close();
        } else if (!backupExistingTarget(dst, stepBackupRoot, &bakPath, &err)) {
            rec.state = StepRunState::Failed;
            rec.errorMessage = err;
            rec.summary = err;
            log(QStringLiteral("失败：%1").arg(err));
            rec.elapsedMs = timer.elapsed();
            rec.endTime = QDateTime::currentDateTime();
            return rec;
        }
        rec.rollbackRootDir = QFileInfo(dst).dir().absolutePath();

        if (usePrivileged) {
            const QString tmpPath = QDir::temp().filePath(
                QStringLiteral("tw_cfg_%1.tmp").arg(QUuid::createUuid().toString(QUuid::WithoutBraces).left(8)));
            QFile tf(tmpPath);
            if (!tf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                rec.state = StepRunState::Failed;
                rec.errorMessage = QStringLiteral("无法写入临时配置文件：%1").arg(tmpPath);
                rec.summary = rec.errorMessage;
                log(QStringLiteral("失败：%1").arg(rec.errorMessage));
                rec.elapsedMs = timer.elapsed();
                rec.endTime = QDateTime::currentDateTime();
                return rec;
            }
            tf.write(prev.afterBytes);
            tf.close();
            // 使用 cat > dst 原位覆写，完整保留原文件 inode、属主(uid/gid)、权限位与麒麟安全上下文(KYSEC/SELinux)
            const QString cmd = QStringLiteral("cat -- %1 > %2 && rm -f -- %1")
                                    .arg(shellQuote(tmpPath), shellQuote(dst));
            QByteArray so, se;
            bool canceled = false;
            if (!runShellAsUser(step.runAsUser.trimmed(), step.runAsPassword, cmd,
                                isCanceled, &so, &se, &canceled, &err)) {
                QFile::remove(tmpPath);
                rec.state = canceled ? StepRunState::Canceled : StepRunState::Failed;
                rec.errorMessage = err;
                rec.summary = err;
                log(QStringLiteral("失败：%1").arg(err));
                rec.elapsedMs = timer.elapsed();
                rec.endTime = QDateTime::currentDateTime();
                return rec;
            }
        } else {
            const QFile::Permissions origPerm = QFileInfo(dst).permissions();
            QSaveFile sf(dst);
            if (!sf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                rec.state = StepRunState::Failed;
                rec.errorMessage = QStringLiteral("无法写入目标配置文件：%1").arg(sf.errorString());
                rec.summary = rec.errorMessage;
                log(QStringLiteral("失败：%1").arg(rec.errorMessage));
                rec.elapsedMs = timer.elapsed();
                rec.endTime = QDateTime::currentDateTime();
                return rec;
            }
            sf.write(prev.afterBytes);
            if (!sf.commit()) {
                rec.state = StepRunState::Failed;
                rec.errorMessage = QStringLiteral("提交保存配置文件失败：%1").arg(sf.errorString());
                rec.summary = rec.errorMessage;
                log(QStringLiteral("失败：%1").arg(rec.errorMessage));
                rec.elapsedMs = timer.elapsed();
                rec.endTime = QDateTime::currentDateTime();
                return rec;
            }
            QFile::setPermissions(dst, origPerm);
        }

        rec.rollbackEntries.append(FileRollbackEntry{dst, true, bakPath});
        for (const QString &d : prev.changeDetails)
            log(QStringLiteral("  • %1").arg(d));
        rec.state = StepRunState::Success;
        rec.filesProcessed = 1;
        rec.summary = QStringLiteral("配置修改完成（生效 %1 条规则）→ %2").arg(prev.appliedRuleCount).arg(QFileInfo(dst).fileName());
        log(rec.summary);
        rec.elapsedMs = timer.elapsed();
        rec.endTime = QDateTime::currentDateTime();
        return rec;
    }

    if (step.type == StepType::CreateDirectory) {
        const QString cleanDst = QDir::cleanPath(QFileInfo(dst).absoluteFilePath());
        if (cleanDst.isEmpty()) {
            rec.state = StepRunState::Failed;
            rec.errorMessage = QStringLiteral("新建目录路径不能为空");
            rec.summary = rec.errorMessage;
            log(QStringLiteral("失败：%1").arg(rec.errorMessage));
            rec.elapsedMs = timer.elapsed();
            rec.endTime = QDateTime::currentDateTime();
            return rec;
        }

        // 记录本次实际需要新建的目录层级（浅到深），确保回退时绝不误删原有目录
        QStringList toCreate;
        if (!QFileInfo(cleanDst).isDir()) {
            QString cur = cleanDst;
            while (!cur.isEmpty() && cur != QLatin1String("/") && !QFileInfo::exists(cur)) {
                toCreate.prepend(cur);
                const QString parent = QDir::cleanPath(QFileInfo(cur).dir().absolutePath());
                if (parent == cur)
                    break;
                cur = parent;
            }
        }

        if (toCreate.isEmpty() && QFileInfo(cleanDst).isDir()) {
            rec.state = StepRunState::Success;
            rec.filesProcessed = 0;
            rec.summary = QStringLiteral("目录已存在，无需重复创建 → %1").arg(cleanDst);
            log(rec.summary);
            rec.elapsedMs = timer.elapsed();
            rec.endTime = QDateTime::currentDateTime();
            return rec;
        }

        if (usePrivileged) {
            if (step.runAsPassword.isEmpty()) {
                rec.state = StepRunState::Failed;
                rec.errorMessage = QStringLiteral("指定以用户 %1 执行，但未输入密码").arg(step.runAsUser.trimmed());
                rec.summary = rec.errorMessage;
                log(QStringLiteral("失败：%1").arg(rec.errorMessage));
                rec.elapsedMs = timer.elapsed();
                rec.endTime = QDateTime::currentDateTime();
                return rec;
            }
            const QString cmd = QStringLiteral("mkdir -p %1").arg(shellQuote(cleanDst));
            QByteArray stdOut, stdErr;
            bool canceled = false;
            QString err;
            if (!runShellAsUser(step.runAsUser.trimmed(), step.runAsPassword, cmd,
                                isCanceled, &stdOut, &stdErr, &canceled, &err)) {
                rec.state = canceled ? StepRunState::Canceled : StepRunState::Failed;
                rec.errorMessage = err;
                rec.summary = err;
                log(QStringLiteral("失败：%1").arg(err));
            } else {
                rec.state = StepRunState::Success;
                rec.createdDirs = toCreate;
                rec.summary = QStringLiteral("已以用户 %1 创建目录 → %2").arg(step.runAsUser.trimmed(), cleanDst);
                log(rec.summary);
            }
            rec.elapsedMs = timer.elapsed();
            rec.endTime = QDateTime::currentDateTime();
            return rec;
        }

        if (!QDir().mkpath(cleanDst)) {
            rec.state = StepRunState::Failed;
            rec.errorMessage = QStringLiteral("无法创建目录（请检查权限）：%1").arg(cleanDst);
            rec.summary = rec.errorMessage;
            log(QStringLiteral("失败：%1").arg(rec.errorMessage));
        } else {
            rec.state = StepRunState::Success;
            rec.createdDirs = toCreate;
            rec.summary = QStringLiteral("新建目录完成 → %1").arg(cleanDst);
            log(rec.summary);
        }
        rec.elapsedMs = timer.elapsed();
        rec.endTime = QDateTime::currentDateTime();
        return rec;
    }

    if (step.type == StepType::ExtractArchive) {
        QStringList entries;
        QString err;
        if (!listArchiveEntries(src, &entries, &err, isCanceled)) {
            rec.state = StepRunState::Failed;
            rec.errorMessage = err;
            rec.summary = err;
            log(QStringLiteral("失败：%1").arg(err));
            rec.elapsedMs = timer.elapsed();
            rec.endTime = QDateTime::currentDateTime();
            return rec;
        }
        if (!QDir().mkpath(dst)) {
            rec.state = StepRunState::Failed;
            rec.errorMessage = QStringLiteral("无法创建解压目标目录：%1").arg(dst);
            rec.summary = rec.errorMessage;
            log(QStringLiteral("失败：%1").arg(rec.errorMessage));
            rec.elapsedMs = timer.elapsed();
            rec.endTime = QDateTime::currentDateTime();
            return rec;
        }

        rec.rollbackRootDir = QFileInfo(dst).absoluteFilePath();
        const QDir dstDir(dst);
        rec.rollbackEntries.reserve(entries.size());
        for (const QString &rel : entries) {
            const QString targetFile = dstDir.filePath(rel);
            const QFileInfo tFi(targetFile);
            const bool existed = tFi.exists() || tFi.isSymLink();
            QString bakPath;
            if (existed && !stepBackupRoot.isEmpty()) {
                if (!backupExistingTarget(targetFile, stepBackupRoot, &bakPath, &err)) {
                    rec.state = StepRunState::Failed;
                    rec.errorMessage = err;
                    rec.summary = err;
                    log(QStringLiteral("失败：%1").arg(err));
                    rec.elapsedMs = timer.elapsed();
                    rec.endTime = QDateTime::currentDateTime();
                    return rec;
                }
            }
            rec.rollbackEntries.append(FileRollbackEntry{targetFile, existed, bakPath});
        }

        QByteArray stdOut, stdErr;
        bool canceled = false;
        const bool ok = isZipArchive(src)
            ? runProcessWithCancel(QStringLiteral("unzip"), {QStringLiteral("-o"), src, QStringLiteral("-d"), dst},
                                   isCanceled, &stdOut, &stdErr, &canceled, &err)
            : runProcessWithCancel(QStringLiteral("tar"), {QStringLiteral("-xf"), src, QStringLiteral("-C"), dst},
                                   isCanceled, &stdOut, &stdErr, &canceled, &err);
        if (canceled) {
            rec.state = StepRunState::Canceled;
            rec.summary = QStringLiteral("用户取消了解压操作");
            log(rec.summary);
        } else if (!ok) {
            rec.state = StepRunState::Failed;
            rec.errorMessage = err;
            rec.summary = err;
            log(QStringLiteral("失败：%1").arg(err));
        } else {
            rec.state = StepRunState::Success;
            rec.filesProcessed = entries.size();
            rec.summary = QStringLiteral("解压完成，共 %1 个文件").arg(entries.size());
            log(rec.summary);
        }
        rec.elapsedMs = timer.elapsed();
        rec.endTime = QDateTime::currentDateTime();
        return rec;
    }

    if (step.type == StepType::MoveDirectory) {
        const QFileInfo srcFi(src);
        if (!usePrivileged && (!srcFi.exists() || !srcFi.isDir())) {
            rec.state = StepRunState::Failed;
            rec.errorMessage = QStringLiteral("迁移源目录不存在：%1").arg(src);
            rec.summary = rec.errorMessage;
            log(QStringLiteral("失败：%1").arg(rec.errorMessage));
            rec.elapsedMs = timer.elapsed();
            rec.endTime = QDateTime::currentDateTime();
            return rec;
        }
        const QString effectiveDstRoot = (step.dirCopyMode == DirCopyMode::IncludeSelf)
            ? QDir(dst).filePath(srcFi.fileName())
            : dst;

        if (usePrivileged) {
            if (step.runAsPassword.isEmpty()) {
                rec.state = StepRunState::Failed;
                rec.errorMessage = QStringLiteral("指定以用户 %1 执行，但未输入密码").arg(step.runAsUser.trimmed());
                rec.summary = rec.errorMessage;
                log(QStringLiteral("失败：%1").arg(rec.errorMessage));
                rec.elapsedMs = timer.elapsed();
                rec.endTime = QDateTime::currentDateTime();
                return rec;
            }
            const QString cmd = (step.dirCopyMode == DirCopyMode::IncludeSelf)
                ? QStringLiteral("mkdir -p %1 && mv -f %2 %3")
                      .arg(shellQuote(QFileInfo(effectiveDstRoot).dir().absolutePath()),
                           shellQuote(src), shellQuote(effectiveDstRoot))
                : QStringLiteral("mkdir -p %1 && cp -a %2/. %1/ && rm -rf %2")
                      .arg(shellQuote(effectiveDstRoot), shellQuote(src));
            QByteArray stdOut, stdErr;
            bool canceled = false;
            QString err;
            if (!runShellAsUser(step.runAsUser.trimmed(), step.runAsPassword, cmd,
                                isCanceled, &stdOut, &stdErr, &canceled, &err)) {
                rec.state = canceled ? StepRunState::Canceled : StepRunState::Failed;
                rec.errorMessage = err;
                rec.summary = err;
                log(QStringLiteral("失败：%1").arg(err));
            } else {
                rec.state = StepRunState::Success;
                if (step.dirCopyMode == DirCopyMode::IncludeSelf) {
                    rec.movedFromPath = src;
                    rec.movedToPath = effectiveDstRoot;
                }
                rec.summary = QStringLiteral("已以用户 %1 迁移目录 → %2").arg(step.runAsUser.trimmed(), effectiveDstRoot);
                log(rec.summary);
            }
            rec.elapsedMs = timer.elapsed();
            rec.endTime = QDateTime::currentDateTime();
            return rec;
        }

        // 当前用户直接迁移：IncludeSelf 且目标尚不存在时优先 O(1) 原子 rename
        if (step.dirCopyMode == DirCopyMode::IncludeSelf && !QFileInfo::exists(effectiveDstRoot)) {
            const QDir parentDir = QFileInfo(effectiveDstRoot).dir();
            if (!parentDir.exists() && !parentDir.mkpath(QStringLiteral("."))) {
                rec.state = StepRunState::Failed;
                rec.errorMessage = QStringLiteral("无法创建目标父目录：%1").arg(parentDir.absolutePath());
                rec.summary = rec.errorMessage;
                log(QStringLiteral("失败：%1").arg(rec.errorMessage));
                rec.elapsedMs = timer.elapsed();
                rec.endTime = QDateTime::currentDateTime();
                return rec;
            }
            if (QDir().rename(src, effectiveDstRoot)) {
                int movedFiles = 0;
                QDirIterator cntIt(effectiveDstRoot, QDir::Files | QDir::System | QDir::NoDotAndDotDot,
                                   QDirIterator::Subdirectories);
                while (cntIt.hasNext()) {
                    cntIt.next();
                    ++movedFiles;
                }
                rec.state = StepRunState::Success;
                rec.filesProcessed = movedFiles;
                rec.movedFromPath = src;
                rec.movedToPath = effectiveDstRoot;
                rec.summary = QStringLiteral("目录原子迁移完成（%1 个文件）→ %2").arg(movedFiles).arg(effectiveDstRoot);
                log(rec.summary);
                rec.elapsedMs = timer.elapsed();
                rec.endTime = QDateTime::currentDateTime();
                return rec;
            }
        }

        // 跨分区或合并内容迁移：带属性拷贝全部文件与目录 + 删除源目录
        if (!QDir().mkpath(effectiveDstRoot)) {
            rec.state = StepRunState::Failed;
            rec.errorMessage = QStringLiteral("无法创建目标目录：%1").arg(effectiveDstRoot);
            rec.summary = rec.errorMessage;
            log(QStringLiteral("失败：%1").arg(rec.errorMessage));
            rec.elapsedMs = timer.elapsed();
            rec.endTime = QDateTime::currentDateTime();
            return rec;
        }
        rec.rollbackRootDir = QFileInfo(effectiveDstRoot).absoluteFilePath();
        const QDir srcRoot(src);
        const QDir dstRoot(effectiveDstRoot);
        QVector<QPair<QString, QString>> dirPairs;
        dirPairs.append({src, effectiveDstRoot});
        {
            QDirIterator dirIt(src, QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
            while (dirIt.hasNext()) {
                dirIt.next();
                const QString relDir = QDir::cleanPath(srcRoot.relativeFilePath(dirIt.filePath()));
                const QString targetDir = dstRoot.filePath(relDir);
                QDir().mkpath(targetDir);
                dirPairs.append({dirIt.filePath(), targetDir});
            }
        }
        QDirIterator it(src, QDir::Files | QDir::System | QDir::NoDotAndDotDot,
                        QDirIterator::Subdirectories);
        int count = 0;
        while (it.hasNext()) {
            if (isCanceled && isCanceled()) {
                rec.state = StepRunState::Canceled;
                rec.filesProcessed = count;
                rec.summary = QStringLiteral("已取消（已迁移 %1 个文件）").arg(count);
                log(rec.summary);
                rec.elapsedMs = timer.elapsed();
                rec.endTime = QDateTime::currentDateTime();
                return rec;
            }
            it.next();
            const QFileInfo fi = it.fileInfo();
            if (fi.isDir() && !fi.isSymLink())
                continue;
            const QString rel = QDir::cleanPath(srcRoot.relativeFilePath(fi.filePath()));
            const QString targetFile = dstRoot.filePath(rel);
            QString err;
            if (!copySingleFilePreservingMeta(fi.filePath(), targetFile, step.overwrite,
                                              stepBackupRoot, &rec.rollbackEntries, &err)) {
                rec.state = StepRunState::Failed;
                rec.errorMessage = err;
                rec.filesProcessed = count;
                rec.summary = err;
                log(QStringLiteral("失败：%1").arg(err));
                rec.elapsedMs = timer.elapsed();
                rec.endTime = QDateTime::currentDateTime();
                return rec;
            }
            ++count;
        }
        for (int di = dirPairs.size() - 1; di >= 0; --di)
            copyPosixAttributes(dirPairs.at(di).first, dirPairs.at(di).second);
        QDir(src).removeRecursively();
        rec.state = StepRunState::Success;
        rec.filesProcessed = count;
        rec.summary = QStringLiteral("目录迁移完成，共 %1 个文件（%2）")
                          .arg(count)
                          .arg(dirCopyModeName(step.dirCopyMode));
        log(rec.summary);
        rec.elapsedMs = timer.elapsed();
        rec.endTime = QDateTime::currentDateTime();
        return rec;
    }

    if (step.type == StepType::CopyDirectory) {
        const QFileInfo srcFi(src);
        if (!usePrivileged && (!srcFi.exists() || !srcFi.isDir())) {
            rec.state = StepRunState::Failed;
            rec.errorMessage = QStringLiteral("源目录不存在：%1").arg(src);
            rec.summary = rec.errorMessage;
            log(QStringLiteral("失败：%1").arg(rec.errorMessage));
            rec.elapsedMs = timer.elapsed();
            rec.endTime = QDateTime::currentDateTime();
            return rec;
        }
        const QString effectiveDstRoot = (step.dirCopyMode == DirCopyMode::IncludeSelf)
            ? QDir(dst).filePath(srcFi.fileName())
            : dst;

        if (usePrivileged) {
            if (step.runAsPassword.isEmpty()) {
                rec.state = StepRunState::Failed;
                rec.errorMessage = QStringLiteral("指定以用户 %1 执行，但未输入密码").arg(step.runAsUser.trimmed());
                rec.summary = rec.errorMessage;
                log(QStringLiteral("失败：%1").arg(rec.errorMessage));
                rec.elapsedMs = timer.elapsed();
                rec.endTime = QDateTime::currentDateTime();
                return rec;
            }
            const QString flag = step.overwrite ? QStringLiteral("-a") : QStringLiteral("-an");
            const QString cmd = QStringLiteral("mkdir -p %1 && cp %2 %3/. %1/")
                                    .arg(shellQuote(effectiveDstRoot), flag, shellQuote(src));
            QByteArray stdOut, stdErr;
            bool canceled = false;
            QString err;
            if (!runShellAsUser(step.runAsUser.trimmed(), step.runAsPassword, cmd,
                                isCanceled, &stdOut, &stdErr, &canceled, &err)) {
                rec.state = canceled ? StepRunState::Canceled : StepRunState::Failed;
                rec.errorMessage = err;
                rec.summary = err;
                log(QStringLiteral("失败：%1").arg(err));
            } else {
                rec.state = StepRunState::Success;
                rec.summary = QStringLiteral("已以用户 %1 带属性拷贝目录 → %2").arg(step.runAsUser.trimmed(), effectiveDstRoot);
                log(rec.summary);
            }
            rec.elapsedMs = timer.elapsed();
            rec.endTime = QDateTime::currentDateTime();
            return rec;
        }
        if (!QDir().mkpath(effectiveDstRoot)) {
            rec.state = StepRunState::Failed;
            rec.errorMessage = QStringLiteral("无法创建目标目录：%1").arg(effectiveDstRoot);
            rec.summary = rec.errorMessage;
            log(QStringLiteral("失败：%1").arg(rec.errorMessage));
            rec.elapsedMs = timer.elapsed();
            rec.endTime = QDateTime::currentDateTime();
            return rec;
        }

        rec.rollbackRootDir = QFileInfo(effectiveDstRoot).absoluteFilePath();
        const QDir srcRoot(src);
        const QDir dstRoot(effectiveDstRoot);
        QVector<QPair<QString, QString>> dirPairs;
        dirPairs.append({src, effectiveDstRoot});
        {
            QDirIterator dirIt(src, QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
            while (dirIt.hasNext()) {
                dirIt.next();
                const QString relDir = QDir::cleanPath(srcRoot.relativeFilePath(dirIt.filePath()));
                const QString targetDir = dstRoot.filePath(relDir);
                QDir().mkpath(targetDir);
                dirPairs.append({dirIt.filePath(), targetDir});
            }
        }
        QDirIterator it(src, QDir::Files | QDir::System | QDir::NoDotAndDotDot,
                        QDirIterator::Subdirectories);
        int count = 0;
        while (it.hasNext()) {
            if (isCanceled && isCanceled()) {
                rec.state = StepRunState::Canceled;
                rec.filesProcessed = count;
                rec.summary = QStringLiteral("已取消（已拷贝 %1 个文件）").arg(count);
                log(rec.summary);
                rec.elapsedMs = timer.elapsed();
                rec.endTime = QDateTime::currentDateTime();
                return rec;
            }
            it.next();
            const QFileInfo fi = it.fileInfo();
            if (fi.isDir() && !fi.isSymLink())
                continue;
            const QString rel = QDir::cleanPath(srcRoot.relativeFilePath(fi.filePath()));
            const QString targetFile = dstRoot.filePath(rel);
            QString err;
            if (!copySingleFilePreservingMeta(fi.filePath(), targetFile, step.overwrite,
                                              stepBackupRoot, &rec.rollbackEntries, &err)) {
                rec.state = StepRunState::Failed;
                rec.errorMessage = err;
                rec.filesProcessed = count;
                rec.summary = err;
                log(QStringLiteral("失败：%1").arg(err));
                rec.elapsedMs = timer.elapsed();
                rec.endTime = QDateTime::currentDateTime();
                return rec;
            }
            ++count;
        }
        // 文件全部拷贝完毕后按自底向上逆序还原目录权限与时间戳，避免写文件冲掉目录 mtime
        for (int di = dirPairs.size() - 1; di >= 0; --di)
            copyPosixAttributes(dirPairs.at(di).first, dirPairs.at(di).second);
        rec.state = StepRunState::Success;
        rec.filesProcessed = count;
        rec.summary = QStringLiteral("目录拷贝完成，共 %1 个文件（%2）")
                          .arg(count)
                          .arg(dirCopyModeName(step.dirCopyMode));
        log(rec.summary);
        rec.elapsedMs = timer.elapsed();
        rec.endTime = QDateTime::currentDateTime();
        return rec;
    }

    // CopyFile
    const QString targetFile = resolveFileCopyTarget(src, dst);
    if (usePrivileged) {
        if (step.runAsPassword.isEmpty()) {
            rec.state = StepRunState::Failed;
            rec.errorMessage = QStringLiteral("指定以用户 %1 执行，但未输入密码").arg(step.runAsUser.trimmed());
            rec.summary = rec.errorMessage;
            log(QStringLiteral("失败：%1").arg(rec.errorMessage));
            rec.elapsedMs = timer.elapsed();
            rec.endTime = QDateTime::currentDateTime();
            return rec;
        }
        const QString flag = step.overwrite ? QStringLiteral("-a") : QStringLiteral("-an");
        const QString cmd = QStringLiteral("mkdir -p %1 && cp %2 %3 %4")
                                .arg(shellQuote(QFileInfo(targetFile).dir().absolutePath()),
                                     flag, shellQuote(src), shellQuote(targetFile));
        QByteArray stdOut, stdErr;
        bool canceled = false;
        QString err;
        if (!runShellAsUser(step.runAsUser.trimmed(), step.runAsPassword, cmd,
                            isCanceled, &stdOut, &stdErr, &canceled, &err)) {
            rec.state = canceled ? StepRunState::Canceled : StepRunState::Failed;
            rec.errorMessage = err;
            rec.summary = err;
            log(QStringLiteral("失败：%1").arg(err));
        } else {
            rec.state = StepRunState::Success;
            rec.filesProcessed = 1;
            rec.summary = QStringLiteral("已以用户 %1 带属性拷贝文件 → %2").arg(step.runAsUser.trimmed(), targetFile);
            log(rec.summary);
        }
        rec.elapsedMs = timer.elapsed();
        rec.endTime = QDateTime::currentDateTime();
        return rec;
    }

    rec.rollbackRootDir = QFileInfo(targetFile).dir().absolutePath();
    QString err;
    if (!copySingleFilePreservingMeta(src, targetFile, step.overwrite,
                                      stepBackupRoot, &rec.rollbackEntries, &err)) {
        rec.state = StepRunState::Failed;
        rec.errorMessage = err;
        rec.summary = err;
        log(QStringLiteral("失败：%1").arg(err));
    } else {
        rec.state = StepRunState::Success;
        rec.filesProcessed = 1;
        rec.summary = QStringLiteral("文件拷贝完成 → %1").arg(targetFile);
        log(rec.summary);
    }
    rec.elapsedMs = timer.elapsed();
    rec.endTime = QDateTime::currentDateTime();
    return rec;
}

bool rollbackStep(StepExecutionRecord *record,
                  const std::function<void(const QString &line)> &onLog,
                  QString *error)
{
    if (!record) {
        if (error)
            *error = QStringLiteral("回退记录为空");
        return false;
    }
    auto log = [&](const QString &msg) {
        const QString line = QStringLiteral("[%1] [回退] %2")
                                 .arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")), msg);
        record->logs.append(line);
        if (onLog)
            onLog(line);
    };

    if (!record->canRollback()) {
        const QString msg = QStringLiteral("步骤 #%1 (%2) 当前没有可回退的文件变更记录")
                                .arg(record->hierarchyNo, record->stepName);
        if (error)
            *error = msg;
        log(msg);
        return false;
    }

    // 数据库脚本配对回退：执行该步骤指定的成对回退 .sql / .sh 脚本
    if (!record->sqlRollbackScript.isEmpty()) {
        log(QStringLiteral("开始执行数据库配对回退脚本：%1").arg(record->sqlRollbackScript));
        QString outText;
        bool canceled = false;
        QString err;
        const bool ok = executeSingleDbScript(
            record->sqlRollbackProfile, record->sqlRollbackScript, QString(),
            record->sqlRollbackExpandVars, true, QString(),
            record->runAsUser, record->runAsPassword, QString(), record->sqlRollbackPlanVars,
            {}, &outText, &canceled, &err);
        if (!ok) {
            if (error)
                *error = err;
            log(QStringLiteral("数据库回退失败：%1").arg(err));
            return false;
        }
        record->state = StepRunState::RolledBack;
        record->summary = QStringLiteral("已执行数据库配对回退脚本 → %1").arg(QFileInfo(record->sqlRollbackScript).fileName());
        record->sqlRollbackScript.clear();
        log(record->summary);
        return true;
    }

    // 原子目录迁移回退：直接把目录移回原位置
    if (!record->movedFromPath.isEmpty() && !record->movedToPath.isEmpty()) {
        log(QStringLiteral("开始回退目录迁移：%1 → %2").arg(record->movedToPath, record->movedFromPath));
        bool ok = false;
        QString err;
        if (!isCurrentSystemUser(record->runAsUser)) {
            const QString cmd = QStringLiteral("mkdir -p %1 && mv -f %2 %3")
                                    .arg(shellQuote(QFileInfo(record->movedFromPath).dir().absolutePath()),
                                         shellQuote(record->movedToPath),
                                         shellQuote(record->movedFromPath));
            QByteArray so, se;
            bool canceled = false;
            ok = runShellAsUser(record->runAsUser, record->runAsPassword, cmd, {}, &so, &se, &canceled, &err);
        } else {
            const QDir parentDir = QFileInfo(record->movedFromPath).dir();
            if (!parentDir.exists())
                parentDir.mkpath(QStringLiteral("."));
            ok = QDir().rename(record->movedToPath, record->movedFromPath);
            if (!ok)
                err = QStringLiteral("无法将目录移回原路径：%1").arg(record->movedFromPath);
        }
        if (!ok) {
            if (error)
                *error = err;
            log(QStringLiteral("回退失败：%1").arg(err));
            return false;
        }
        record->state = StepRunState::RolledBack;
        record->summary = QStringLiteral("已回退目录迁移 → %1").arg(record->movedFromPath);
        record->movedFromPath.clear();
        record->movedToPath.clear();
        log(record->summary);
        return true;
    }

    // 新建目录回退：仅按深到浅 rmdir 本次实际新建的空目录，绝不删除非空目录或原有目录
    if (!record->createdDirs.isEmpty()) {
        log(QStringLiteral("开始回退新建目录（共 %1 级新建目录）").arg(record->createdDirs.size()));
        int removed = 0;
        int skippedNonEmpty = 0;
        for (int i = record->createdDirs.size() - 1; i >= 0; --i) {
            const QString dirPath = record->createdDirs.at(i);
            if (!QFileInfo(dirPath).isDir())
                continue;
            bool ok = false;
            if (!isCurrentSystemUser(record->runAsUser)) {
                const QString cmd = QStringLiteral("rmdir %1").arg(shellQuote(dirPath));
                QByteArray so, se;
                bool canceled = false;
                QString err;
                ok = runShellAsUser(record->runAsUser, record->runAsPassword, cmd, {}, &so, &se, &canceled, &err);
            } else {
                ok = QDir().rmdir(dirPath);
            }
            if (ok) {
                ++removed;
            } else {
                ++skippedNonEmpty;
                log(QStringLiteral("跳过非空或无权限目录：%1").arg(dirPath));
            }
        }
        record->state = StepRunState::RolledBack;
        record->createdDirs.clear();
        record->summary = QStringLiteral("已回退新建目录：移除 %1 个空目录%2")
                              .arg(removed)
                              .arg(skippedNonEmpty > 0 ? QStringLiteral("（跳过 %1 个非空目录）").arg(skippedNonEmpty) : QString());
        log(record->summary);
        return true;
    }

    int restoredCount = 0;
    int removedCount = 0;
    int warnCount = 0;
    const QString stopDir = record->rollbackRootDir.isEmpty()
        ? QString()
        : QDir::cleanPath(QFileInfo(record->rollbackRootDir).absoluteFilePath());

    log(QStringLiteral("开始回退 #%1 %2（共 %3 项变更记录）")
            .arg(record->hierarchyNo, record->stepName)
            .arg(record->rollbackEntries.size()));

    const bool usePrivRollback = !isCurrentSystemUser(record->runAsUser);
    for (int i = record->rollbackEntries.size() - 1; i >= 0; --i) {
        const FileRollbackEntry &e = record->rollbackEntries.at(i);
        const QFileInfo curFi(e.targetPath);
        if (e.existedBefore) {
            if (e.backupPath.isEmpty() || (!QFileInfo::exists(e.backupPath) && !QFileInfo(e.backupPath).isSymLink())) {
                ++warnCount;
                log(QStringLiteral("警告：未找到原文件备份，跳过恢复 %1（请确保开启“覆盖前备份”）").arg(e.targetPath));
                continue;
            }
            bool ok = false;
            if (usePrivRollback) {
                // 特权用户原位恢复，完整保留 root 等属主、权限位与 KYSEC 上下文
                const QString cmd = QStringLiteral("cat -- %1 > %2")
                                        .arg(shellQuote(e.backupPath), shellQuote(e.targetPath));
                QByteArray so, se;
                bool canceled = false;
                QString err;
                ok = runShellAsUser(record->runAsUser, record->runAsPassword, cmd, {}, &so, &se, &canceled, &err);
                if (!ok)
                    log(QStringLiteral("以用户 %1 恢复失败：%2").arg(record->runAsUser, err));
            } else {
                if (curFi.exists() || curFi.isSymLink())
                    QFile::remove(e.targetPath);
                const QFileInfo bakFi(e.backupPath);
                if (!curFi.dir().exists())
                    curFi.dir().mkpath(QStringLiteral("."));
                if (bakFi.isSymLink()) {
                    ok = QFile::link(bakFi.symLinkTarget(), e.targetPath);
                    if (ok)
                        copyPosixAttributes(e.backupPath, e.targetPath);
                } else {
                    ok = QFile::copy(e.backupPath, e.targetPath);
                    if (ok) {
                        QFile::setPermissions(e.targetPath, bakFi.permissions());
                        copyPosixAttributes(e.backupPath, e.targetPath);
                    }
                }
            }
            if (ok) {
                ++restoredCount;
            } else {
                ++warnCount;
                log(QStringLiteral("恢复失败：%1 <- %2").arg(e.targetPath, e.backupPath));
            }
        } else {
            if (usePrivRollback) {
                const QString cmd = QStringLiteral("rm -f -- %1").arg(shellQuote(e.targetPath));
                QByteArray so, se;
                bool canceled = false;
                QString err;
                if (runShellAsUser(record->runAsUser, record->runAsPassword, cmd, {}, &so, &se, &canceled, &err)) {
                    ++removedCount;
                } else {
                    ++warnCount;
                    log(QStringLiteral("以用户 %1 删除新增文件失败：%2").arg(record->runAsUser, err));
                }
            } else if (curFi.exists() || curFi.isSymLink()) {
                if (QFile::remove(e.targetPath)) {
                    ++removedCount;
                } else {
                    ++warnCount;
                    log(QStringLiteral("删除新增文件失败：%1").arg(e.targetPath));
                }
            }
            // 自底向上清理因该步骤创建的空目录（绝不越过 rollbackRootDir）
            if (!stopDir.isEmpty()) {
                QDir parent = curFi.dir();
                while (true) {
                    const QString curAbs = QDir::cleanPath(parent.absolutePath());
                    if (curAbs.isEmpty() || curAbs == QLatin1String("/") || curAbs.size() < stopDir.size())
                        break;
                    if (curAbs != stopDir && !curAbs.startsWith(stopDir + QLatin1Char('/')))
                        break;
                    if (!parent.entryList(QDir::AllEntries | QDir::NoDotAndDotDot).isEmpty())
                        break;
                    const QString dirName = parent.dirName();
                    if (!parent.cdUp() || !parent.rmdir(dirName))
                        break;
                    if (curAbs == stopDir)
                        break;
                }
            }
        }
    }

    record->state = StepRunState::RolledBack;
    record->rollbackEntries.clear();
    record->summary = QStringLiteral("已回退：恢复 %1 个已有文件，删除 %2 个新增文件%3")
                          .arg(restoredCount)
                          .arg(removedCount)
                          .arg(warnCount > 0 ? QStringLiteral("（%1 项告警）").arg(warnCount) : QString());
    log(record->summary);
    return true;
}

namespace {

void verifyConfigStepRules(const FlattenedStep &fs,
                           const QString &lastExtractDir,
                           const QVector<PlanVariable> &planVars,
                           VerifyResult *res)
{
    const DeployStep &s = fs.step;
    const QString targetPath = normalizeCleanPath(resolveStepPath(s.targetPath, lastExtractDir, planVars));
    QString content;
    QString readErr;
    const bool fileOk = readFileTextMaybePrivileged(targetPath, s.runAsUser, s.runAsPassword, &content, &readErr, s.configEncoding);

    for (const ConfigModifyRule &r : s.configRules) {
        if (!r.enabled)
            continue;
        VerifyItem item;
        item.targetPath = targetPath;
        item.sourceStepIndex = fs.flatIndex;
        item.sourceHierarchyNo = fs.hierarchyNo;
        item.sourceGroupPath = fs.groupPath;
        item.sourceStepName = s.name;

        const QString expSec = expandPlanVariables(r.section.trimmed(), lastExtractDir, planVars);
        const QString expKey = r.key.trimmed();
        const QString expVal = expandPlanVariables(r.value, lastExtractDir, planVars);

        if (!fileOk) {
            item.status = QFileInfo::exists(targetPath) ? VerifyItemStatus::Error : VerifyItemStatus::Missing;
            item.expectedDigest = expVal;
            item.detail = readErr.isEmpty() ? QStringLiteral("目标配置文件不存在：%1").arg(targetPath) : readErr;
            if (item.status == VerifyItemStatus::Error)
                ++res->errorCount;
            else
                ++res->missingCount;
            res->items.append(item);
            continue;
        }

        if (r.format == ConfigFileFormat::BatchTemplate) {
            const BatchTemplateOptions bOpt = parseBatchTemplateOptions(expSec);
            const QVector<QStringList> items = parseBatchTemplateItems(expKey);
            int missingLines = 0;
            QString firstMissing;
            int totalChecks = 0;

            if (bOpt.conflict == QStringLiteral("continue")) {
                // 续编模式：按每条 A 列名称校验其非序号行及 =<ITEM> 映射已落盘
                QString normTpl = expVal;
                normTpl.replace(QStringLiteral("\\n"), QStringLiteral("\n"));
                normTpl.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
                normTpl.replace(QLatin1Char('\r'), QLatin1Char('\n'));
                for (const QStringList &cols : items) {
                    const QString itemName = cols.value(0);
                    for (const QString &rawLn : normTpl.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
                        const QString t = rawLn.trimmed();
                        if (t.isEmpty())
                            continue;
                        if (t.contains(QStringLiteral("{INDEX")) || t.contains(QStringLiteral("{SEQ"))) {
                            // 至少校验 =<ITEM> 映射存在（若模板行含 {ITEM}）
                            if (t.contains(QStringLiteral("{ITEM}"))) {
                                ++totalChecks;
                                const QString suffix = QStringLiteral("=%1").arg(itemName);
                                if (!content.contains(suffix)) {
                                    ++missingLines;
                                    if (firstMissing.isEmpty())
                                        firstMissing = suffix;
                                }
                            }
                            continue;
                        }
                        QString checkLine = expandBatchTemplateItemText(t, bOpt.startIndex, cols);
                        ++totalChecks;
                        if (!content.contains(checkLine)) {
                            ++missingLines;
                            if (firstMissing.isEmpty())
                                firstMissing = checkLine;
                        }
                    }
                }
            } else {
                const QString rendered = renderBatchTemplatePreview(expSec, expKey, expVal, lastExtractDir, planVars);
                const QStringList expectedLines = rendered.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
                for (const QString &el : expectedLines) {
                    const QString t = el.trimmed();
                    if (t.isEmpty())
                        continue;
                    ++totalChecks;
                    if (!content.contains(t)) {
                        ++missingLines;
                        if (firstMissing.isEmpty())
                            firstMissing = t;
                    }
                }
            }

            item.sourcePath = QStringLiteral("batch:(%1 项)").arg(items.size());
            item.expectedDigest = QStringLiteral("展开 %1 项 / %2 项校验").arg(items.size()).arg(totalChecks);
            if (missingLines == 0 && totalChecks > 0) {
                item.actualDigest = QStringLiteral("全部命中");
                item.status = VerifyItemStatus::Pass;
                item.detail = QStringLiteral("批量模板展开的全部 %1 项配置均已落盘").arg(items.size());
                ++res->passCount;
            } else {
                item.actualDigest = QStringLiteral("缺失 %1 项").arg(missingLines);
                item.status = VerifyItemStatus::Mismatch;
                item.detail = QStringLiteral("批量模板未完全落盘（缺失 %1 项，首项：%2）").arg(missingLines).arg(firstMissing);
                ++res->mismatchCount;
            }
            res->items.append(item);
            continue;
        }

        if (r.format == ConfigFileFormat::Xml) {
            if (r.action == ConfigModifyAction::InsertComment) {
                const QString cText = expVal.trimmed();
                item.sourcePath = QStringLiteral("xml:(注释)");
                item.expectedDigest = QStringLiteral("<!-- %1 -->").arg(cText);
                const bool found = content.contains(cText);
                item.actualDigest = found ? item.expectedDigest : QStringLiteral("(缺失)");
                if (found) {
                    item.status = VerifyItemStatus::Pass;
                    item.detail = QStringLiteral("XML 注释已存在");
                    ++res->passCount;
                } else {
                    item.status = VerifyItemStatus::Missing;
                    item.detail = QStringLiteral("未找到预期 XML 注释：%1").arg(cText);
                    ++res->missingCount;
                }
            } else {
                const QString attrName = normalizeXmlAttrName(expKey);
                const QString tag = attrName.isEmpty() ? expSec : QStringLiteral("%1/@%2").arg(expSec, attrName);
                item.sourcePath = tag;
                QString actualVal;
                bool found = false;
                const bool parseOk = readXmlNodeValue(content, expSec, expKey, &actualVal, &found);
                if (!parseOk) {
                    item.status = VerifyItemStatus::Error;
                    item.expectedDigest = expVal;
                    item.actualDigest = QStringLiteral("(XML解析失败)");
                    item.detail = QStringLiteral("目标 XML 文件解析失败");
                    ++res->errorCount;
                } else if (r.action == ConfigModifyAction::DeleteKey) {
                    item.expectedDigest = QStringLiteral("(已删除)");
                    item.actualDigest = found ? actualVal : QStringLiteral("(已删除)");
                    if (!found) {
                        item.status = VerifyItemStatus::Pass;
                        item.detail = QStringLiteral("XML 项 %1 已成功删除").arg(tag);
                        ++res->passCount;
                    } else {
                        item.status = VerifyItemStatus::Mismatch;
                        item.detail = QStringLiteral("XML 项 %1 仍存在（当前值：%2）").arg(tag, actualVal);
                        ++res->mismatchCount;
                    }
                } else {
                    item.expectedDigest = expVal;
                    item.actualDigest = found ? actualVal : QStringLiteral("(缺失)");
                    if (found && actualVal == expVal) {
                        item.status = VerifyItemStatus::Pass;
                        item.detail = QStringLiteral("XML 项 %1 校验一致（%2）").arg(tag, actualVal);
                        ++res->passCount;
                    } else if (!found) {
                        item.status = VerifyItemStatus::Missing;
                        item.detail = QStringLiteral("XML 项 %1 缺失（期望：%2）").arg(tag, expVal);
                        ++res->missingCount;
                    } else {
                        item.status = VerifyItemStatus::Mismatch;
                        item.detail = QStringLiteral("XML 项 %1 不一致（期望：%2，实际：%3）").arg(tag, expVal, actualVal);
                        ++res->mismatchCount;
                    }
                }
            }
        } else if (r.action == ConfigModifyAction::InsertComment) {
            const QString cLine = formatCommentLine(expVal);
            item.sourcePath = QStringLiteral("(注释行)");
            item.expectedDigest = cLine;
            bool found = false;
            for (const QString &ln : content.split(QLatin1Char('\n'))) {
                if (ln.trimmed() == cLine) {
                    found = true;
                    break;
                }
            }
            item.actualDigest = found ? cLine : QStringLiteral("(缺失)");
            if (found) {
                item.status = VerifyItemStatus::Pass;
                item.detail = QStringLiteral("注释行已存在");
                ++res->passCount;
            } else {
                item.status = VerifyItemStatus::Missing;
                item.detail = QStringLiteral("未找到预期注释行：%1").arg(cLine);
                ++res->missingCount;
            }
        } else if (r.format == ConfigFileFormat::HostsMapping) {
            const QString hostName = expandPlanVariables(expKey, lastExtractDir, planVars);
            item.sourcePath = QStringLiteral("hosts:%1").arg(hostName);
            QString actualIp;
            const bool found = readHostsIpForHostname(content, hostName, &actualIp);
            if (r.action == ConfigModifyAction::DeleteKey) {
                item.expectedDigest = QStringLiteral("(已删除)");
                item.actualDigest = found ? actualIp : QStringLiteral("(已删除)");
                if (!found) {
                    item.status = VerifyItemStatus::Pass;
                    item.detail = QStringLiteral("hosts 主机 %1 已成功删除").arg(hostName);
                    ++res->passCount;
                } else {
                    item.status = VerifyItemStatus::Mismatch;
                    item.detail = QStringLiteral("hosts 主机 %1 仍存在（当前 IP：%2）").arg(hostName, actualIp);
                    ++res->mismatchCount;
                }
            } else {
                item.expectedDigest = expVal;
                item.actualDigest = found ? actualIp : QStringLiteral("(缺失)");
                if (found && actualIp == expVal) {
                    item.status = VerifyItemStatus::Pass;
                    item.detail = QStringLiteral("hosts 映射 %1 → %2 校验一致").arg(actualIp, hostName);
                    ++res->passCount;
                } else if (!found) {
                    item.status = VerifyItemStatus::Missing;
                    item.detail = QStringLiteral("hosts 中未找到主机 %1（期望 IP：%2）").arg(hostName, expVal);
                    ++res->missingCount;
                } else {
                    item.status = VerifyItemStatus::Mismatch;
                    item.detail = QStringLiteral("hosts 主机 %1 的 IP 不一致（期望：%2，实际：%3）").arg(hostName, expVal, actualIp);
                    ++res->mismatchCount;
                }
            }
        } else if (r.format == ConfigFileFormat::Ini || r.format == ConfigFileFormat::KeyValue) {
            const QString tag = (r.format == ConfigFileFormat::Ini && !expSec.isEmpty())
                ? QStringLiteral("[%1] %2").arg(expSec, expKey)
                : expKey;
            item.sourcePath = tag;
            QString actualVal;
            const bool found = readIniOrKvValue(content, r.format, expSec, expKey, &actualVal);
            if (r.action == ConfigModifyAction::DeleteKey) {
                item.expectedDigest = QStringLiteral("(已删除)");
                item.actualDigest = found ? actualVal : QStringLiteral("(已删除)");
                if (!found) {
                    item.status = VerifyItemStatus::Pass;
                    item.detail = QStringLiteral("配置项 %1 已成功删除").arg(tag);
                    ++res->passCount;
                } else {
                    item.status = VerifyItemStatus::Mismatch;
                    item.detail = QStringLiteral("配置项 %1 仍存在（当前值：%2）").arg(tag, actualVal);
                    ++res->mismatchCount;
                }
            } else {
                item.expectedDigest = expVal;
                item.actualDigest = found ? actualVal : QStringLiteral("(缺失)");
                if (found && actualVal == expVal) {
                    item.status = VerifyItemStatus::Pass;
                    item.detail = QStringLiteral("配置项 %1 校验一致（%2）").arg(tag, actualVal);
                    ++res->passCount;
                } else if (!found) {
                    item.status = VerifyItemStatus::Missing;
                    item.detail = QStringLiteral("配置项 %1 缺失（期望：%2）").arg(tag, expVal);
                    ++res->missingCount;
                } else {
                    item.status = VerifyItemStatus::Mismatch;
                    item.detail = QStringLiteral("配置项 %1 不一致（期望：%2，实际：%3）").arg(tag, expVal, actualVal);
                    ++res->mismatchCount;
                }
            }
        } else {
            item.sourcePath = expSec;
            item.expectedDigest = (r.action == ConfigModifyAction::DeleteKey) ? QStringLiteral("(已删除)") : expVal;
            const bool ok = (r.action == ConfigModifyAction::DeleteKey)
                ? !content.contains(expSec)
                : (expVal.isEmpty() || content.contains(expVal));
            item.actualDigest = ok ? item.expectedDigest : QStringLiteral("(不匹配)");
            if (ok) {
                item.status = VerifyItemStatus::Pass;
                item.detail = QStringLiteral("配置替换校验通过");
                ++res->passCount;
            } else {
                item.status = VerifyItemStatus::Mismatch;
                item.detail = QStringLiteral("配置文件中未检测到预期替换内容");
                ++res->mismatchCount;
            }
        }
        res->items.append(item);
    }
}

void verifySqlStepAssertion(const FlattenedStep &fs,
                            const QString &lastExtractDir,
                            const DeployPlan &plan,
                            VerifyResult *res)
{
    const DeployStep &s = fs.step;
    if (s.sqlVerifyQuery.trimmed().isEmpty()) {
        VerifyItem item;
        item.sourceStepIndex = fs.flatIndex;
        item.sourceHierarchyNo = fs.hierarchyNo;
        item.sourceGroupPath = fs.groupPath;
        item.sourceStepName = s.name;
        item.targetPath = QStringLiteral("(共 %1 个 SQL/Shell 脚本)").arg(s.sqlScripts.size());
        item.expectedDigest = QStringLiteral("(已配置)");
        item.actualDigest = QStringLiteral("(无断言SQL)");
        item.status = VerifyItemStatus::Pass;
        item.detail = QStringLiteral("未配置 SQL 校验断言（建议补充 SELECT 校验语句）");
        ++res->passCount;
        res->items.append(item);
        return;
    }

    const DbConnectionProfile *prof = nullptr;
    for (const DbConnectionProfile &dp : plan.dbProfiles) {
        if (dp.id == s.dbProfileId) {
            prof = &dp;
            break;
        }
    }
    VerifyItem item;
    item.sourceStepIndex = fs.flatIndex;
    item.sourceHierarchyNo = fs.hierarchyNo;
    item.sourceGroupPath = fs.groupPath;
    item.sourceStepName = s.name;
    item.targetPath = prof
        ? QStringLiteral("[%1] %2").arg(prof->name, expandPlanVariables(prof->database, lastExtractDir, plan.variables))
        : QStringLiteral("(未关联数据源)");
    item.sourcePath = s.sqlVerifyQuery.trimmed();
    const QString expected = expandPlanVariables(s.sqlVerifyExpected.trimmed(), lastExtractDir, plan.variables);
    item.expectedDigest = expected.isEmpty() ? QStringLiteral("(非空)") : expected;

    if (!prof) {
        item.status = VerifyItemStatus::Error;
        item.detail = QStringLiteral("未找到关联数据源，无法执行 SQL 校验查询");
        ++res->errorCount;
        res->items.append(item);
        return;
    }

    QString actual;
    QString err;
    if (!executeSqlQueryForVerify(*prof, s.sqlVerifyQuery, plan.variables, &actual, &err)) {
        item.status = VerifyItemStatus::Error;
        item.actualDigest = QStringLiteral("(查询失败)");
        item.detail = QStringLiteral("SQL 校验执行失败：%1").arg(err);
        ++res->errorCount;
    } else {
        item.actualDigest = actual;
        const bool ok = expected.isEmpty() ? !actual.isEmpty() : (actual == expected || actual.contains(expected));
        if (ok) {
            item.status = VerifyItemStatus::Pass;
            item.detail = QStringLiteral("SQL 断言校验通过（返回：%1）").arg(actual);
            ++res->passCount;
        } else {
            item.status = VerifyItemStatus::Mismatch;
            item.detail = QStringLiteral("SQL 断言不一致：预期 %1，实际 %2").arg(expected, actual);
            ++res->mismatchCount;
        }
    }
    res->items.append(item);
}

void verifyCrossFileSharedVariables(const QVector<QPair<FlattenedStep, QString>> &configSteps,
                                    const DeployPlan &plan,
                                    VerifyResult *res)
{
    for (const PlanVariable &pv : plan.variables) {
        const QString varKey = pv.key.trimmed();
        if (varKey.isEmpty())
            continue;
        const QString token = QStringLiteral("${%1}").arg(varKey);

        struct RefCheck {
            QString targetFile;
            QString fileName;
            QString label;
            QString expectedVal;
            QString actualVal;
            bool ok = false;
        };
        QVector<RefCheck> checks;
        QSet<QString> distinctFiles;

        for (const auto &pair : configSteps) {
            const DeployStep &s = pair.first.step;
            const QString target = normalizeCleanPath(resolveStepPath(s.targetPath, pair.second, plan.variables));
            QString content;
            const bool fileExists = readFileTextMaybePrivileged(target, s.runAsUser, s.runAsPassword, &content, nullptr, s.configEncoding);

            for (const ConfigModifyRule &r : s.configRules) {
                if (!r.enabled || r.action == ConfigModifyAction::DeleteKey
                    || r.action == ConfigModifyAction::InsertComment) {
                    continue;
                }
                if (r.format != ConfigFileFormat::Ini && r.format != ConfigFileFormat::KeyValue
                    && r.format != ConfigFileFormat::HostsMapping && r.format != ConfigFileFormat::Xml) {
                    continue;
                }
                if (!r.value.contains(token))
                    continue;
                distinctFiles.insert(target);

                RefCheck rc;
                rc.targetFile = target;
                rc.fileName = QFileInfo(target).fileName();
                const QString expSec = expandPlanVariables(r.section.trimmed(), pair.second, plan.variables);
                const QString expKey = expandPlanVariables(r.key.trimmed(), pair.second, plan.variables);
                rc.expectedVal = expandPlanVariables(r.value, pair.second, plan.variables);
                if (r.format == ConfigFileFormat::HostsMapping) {
                    rc.label = QStringLiteral("%1:hosts(%2)").arg(rc.fileName, expKey);
                } else if (r.format == ConfigFileFormat::Xml) {
                    const QString attr = normalizeXmlAttrName(expKey);
                    rc.label = attr.isEmpty() ? QStringLiteral("%1:%2").arg(rc.fileName, expSec)
                                              : QStringLiteral("%1:%2/@%3").arg(rc.fileName, expSec, attr);
                } else {
                    rc.label = expSec.isEmpty() ? QStringLiteral("%1:%2").arg(rc.fileName, expKey)
                                                : QStringLiteral("%1:[%2]%3").arg(rc.fileName, expSec, expKey);
                }

                if (fileExists) {
                    if (r.format == ConfigFileFormat::HostsMapping) {
                        QString actualIp;
                        if (readHostsIpForHostname(content, expKey, &actualIp)) {
                            rc.actualVal = actualIp;
                            rc.ok = (actualIp == rc.expectedVal);
                        }
                    } else if (r.format == ConfigFileFormat::Xml) {
                        QString actualVal;
                        bool found = false;
                        if (readXmlNodeValue(content, expSec, expKey, &actualVal, &found) && found) {
                            rc.actualVal = actualVal;
                            rc.ok = (actualVal == rc.expectedVal);
                        }
                    } else {
                        const QStringList lines = content.split(QLatin1Char('\n'));
                        QString curSec;
                        for (const QString &ln : lines) {
                            const QString trimmed = ln.trimmed();
                            QString sec;
                            if (r.format == ConfigFileFormat::Ini && parseIniSectionHeader(trimmed, &sec)) {
                                curSec = sec;
                                continue;
                            }
                            if (r.format == ConfigFileFormat::Ini && !expSec.isEmpty() && curSec != expSec)
                                continue;
                            QString k, v;
                            if (parseKeyValueLine(ln, &k, &v, nullptr, nullptr) && k == expKey) {
                                rc.actualVal = v;
                                rc.ok = (v == rc.expectedVal);
                                break;
                            }
                        }
                    }
                }
                checks.append(rc);
            }
        }

        if (distinctFiles.size() < 2)
            continue;

        QStringList fileNames;
        QStringList mismatches;
        for (const RefCheck &rc : checks) {
            if (!fileNames.contains(rc.fileName))
                fileNames.append(rc.fileName);
            if (!rc.ok) {
                mismatches.append(QStringLiteral("%1=%2(应为%3)")
                                      .arg(rc.label, rc.actualVal.isEmpty() ? QStringLiteral("<缺失>") : rc.actualVal,
                                           rc.expectedVal));
            }
        }

        VerifyItem item;
        item.sourceStepIndex = -1;
        item.sourceHierarchyNo = QStringLiteral("一致");
        item.sourceStepName = QStringLiteral("共享变量 ${%1} 跨文件一致").arg(varKey);
        item.targetPath = QStringLiteral("%1 个文件：%2").arg(fileNames.size()).arg(fileNames.join(QStringLiteral(", ")));
        item.expectedDigest = pv.value;
        if (mismatches.isEmpty()) {
            item.actualDigest = pv.value;
            item.status = VerifyItemStatus::Pass;
            item.detail = QStringLiteral("共享参数 ${%1}=%2 在 %3 个配置文件中完全一致")
                              .arg(varKey, pv.value)
                              .arg(fileNames.size());
            ++res->passCount;
        } else {
            item.actualDigest = QStringLiteral("(%1 处偏离)").arg(mismatches.size());
            item.status = VerifyItemStatus::Mismatch;
            item.detail = QStringLiteral("跨文件一致性偏差：%1").arg(mismatches.join(QStringLiteral("；")));
            ++res->mismatchCount;
        }
        res->items.append(item);
    }
}

} // namespace

VerifyResult verifyFullPlan(const DeployPlan &plan, const std::function<bool()> &isCanceled)
{
    QElapsedTimer timer;
    timer.start();

    VerifyResult res;
    res.isFullVerify = true;
    res.timestamp = QDateTime::currentDateTime();

    const QVector<FlattenedStep> flat = flattenPlanSteps(plan);
    QHash<QString, int> activeIndexByTarget;
    QVector<QPair<FlattenedStep, QString>> configStepsToVerify;
    QVector<QPair<FlattenedStep, QString>> sqlStepsToVerify;
    QString lastExtractDir;

    for (const FlattenedStep &fs : flat) {
        if (isCanceled && isCanceled())
            break;
        if (!fs.effectiveEnabled)
            continue;
        const DeployStep &s = fs.step;

        if (s.type == StepType::ExecuteSql) {
            sqlStepsToVerify.append({fs, lastExtractDir});
            continue;
        }

        if (s.type == StepType::ModifyConfig) {
            const QString cfgTarget = normalizeCleanPath(resolveStepPath(s.targetPath, lastExtractDir, plan.variables));
            if (activeIndexByTarget.contains(cfgTarget)) {
                const int prevIdx = activeIndexByTarget.value(cfgTarget);
                VerifyItem &prev = res.items[prevIdx];
                prev.status = VerifyItemStatus::Overridden;
                prev.overriddenByStepIndex = fs.flatIndex;
                prev.overriddenByHierarchyNo = fs.hierarchyNo;
                prev.detail = QStringLiteral("已被步骤 #%1 (%2) 修改配置项").arg(fs.hierarchyNo, s.name);
            }
            configStepsToVerify.append({fs, lastExtractDir});
            continue;
        }

        QVector<TargetMapping> mappings;
        QString err;
        if (!collectStepMappings(s, lastExtractDir, &mappings, &err)) {
            VerifyItem item;
            item.sourcePath = resolveStepPath(s.sourcePath, lastExtractDir);
            item.targetPath = resolveStepPath(s.targetPath, lastExtractDir);
            item.sourceStepIndex = fs.flatIndex;
            item.sourceHierarchyNo = fs.hierarchyNo;
            item.sourceGroupPath = fs.groupPath;
            item.sourceStepName = s.name;
            item.status = VerifyItemStatus::Error;
            item.detail = err;
            res.items.append(item);
            continue;
        }

        if (s.type == StepType::ExtractArchive)
            lastExtractDir = resolveStepPath(s.targetPath, lastExtractDir);

        for (const TargetMapping &m : mappings) {
            if (activeIndexByTarget.contains(m.targetPath)) {
                const int prevIdx = activeIndexByTarget.value(m.targetPath);
                VerifyItem &prev = res.items[prevIdx];
                prev.status = VerifyItemStatus::Overridden;
                prev.overriddenByStepIndex = fs.flatIndex;
                prev.overriddenByHierarchyNo = fs.hierarchyNo;
                prev.detail = QStringLiteral("已被步骤 #%1 (%2) 的同名文件覆盖").arg(fs.hierarchyNo, s.name);
            }

            VerifyItem item;
            item.targetPath = m.targetPath;
            item.sourcePath = m.sourcePath;
            item.sourceStepIndex = fs.flatIndex;
            item.sourceHierarchyNo = fs.hierarchyNo;
            item.sourceGroupPath = fs.groupPath;
            item.sourceStepName = s.name;
            if (m.fromArchive) {
                item.expectedDigest = QStringLiteral("(解压存在)");
            } else {
                bool srcOk = false;
                item.expectedDigest = computeDigestOrLink(m.sourcePath, &item.expectedSize, &srcOk);
                if (!srcOk) {
                    item.status = VerifyItemStatus::Error;
                    item.detail = QStringLiteral("无法读取源文件计算 MD5");
                }
            }
            const int newIdx = res.items.size();
            res.items.append(item);
            activeIndexByTarget.insert(m.targetPath, newIdx);
        }
    }

    // 仅对未被覆盖的最终胜出条目做磁盘 MD5 实测校验。
    for (VerifyItem &item : res.items) {
        if (isCanceled && isCanceled())
            break;
        if (item.status == VerifyItemStatus::Overridden) {
            ++res.overriddenCount;
            continue;
        }
        if (item.status == VerifyItemStatus::Error) {
            ++res.errorCount;
            continue;
        }

        const QFileInfo dstFi(item.targetPath);
        if (!dstFi.exists() && !dstFi.isSymLink()) {
            item.status = VerifyItemStatus::Missing;
            item.detail = QStringLiteral("目标文件不存在");
            ++res.missingCount;
            continue;
        }

        bool dstOk = false;
        item.actualDigest = computeDigestOrLink(item.targetPath, &item.actualSize, &dstOk);
        if (!dstOk) {
            item.status = VerifyItemStatus::Error;
            item.detail = QStringLiteral("无法读取目标文件");
            ++res.errorCount;
            continue;
        }

        if (item.expectedDigest == QStringLiteral("(解压存在)")) {
            item.status = VerifyItemStatus::Pass;
            item.detail = QStringLiteral("解压文件已落盘");
            ++res.passCount;
        } else if (item.actualDigest == item.expectedDigest) {
            item.status = VerifyItemStatus::Pass;
            item.detail = QStringLiteral("MD5 完全一致");
            ++res.passCount;
        } else {
            item.status = VerifyItemStatus::Mismatch;
            item.detail = QStringLiteral("MD5 不一致（源与目标内容不符）");
            ++res.mismatchCount;
        }
    }

    // 逐条校验全部「配置修改」步骤的期望键值
    for (const auto &pair : configStepsToVerify) {
        if (isCanceled && isCanceled())
            break;
        verifyConfigStepRules(pair.first, pair.second, plan.variables, &res);
    }
    // 跨文件共享变量一致性校验（当同一 ${VAR} 被 >=2 个配置文件引用时自动交叉核验）
    if (!configStepsToVerify.isEmpty() && !(isCanceled && isCanceled()))
        verifyCrossFileSharedVariables(configStepsToVerify, plan, &res);

    // 校验全部「数据库/SQL」步骤的 SQL 断言
    for (const auto &pair : sqlStepsToVerify) {
        if (isCanceled && isCanceled())
            break;
        verifySqlStepAssertion(pair.first, pair.second, plan, &res);
    }

    res.elapsedMs = timer.elapsed();
    return res;
}

VerifyResult verifySingleStep(const DeployPlan &plan, int flatStepIndex,
                              const std::function<bool()> &isCanceled)
{
    QElapsedTimer timer;
    timer.start();

    VerifyResult res;
    res.isFullVerify = false;
    res.targetStepIndex = flatStepIndex;
    res.timestamp = QDateTime::currentDateTime();

    const QVector<FlattenedStep> flat = flattenPlanSteps(plan);
    if (flatStepIndex < 0 || flatStepIndex >= flat.size()) {
        res.elapsedMs = timer.elapsed();
        return res;
    }

    const FlattenedStep &cur = flat.at(flatStepIndex);
    res.targetHierarchyNo = cur.hierarchyNo;
    const QString lastExtract = findExtractDirBeforeStep(plan, flatStepIndex);
    const DeployStep &step = cur.step;

    if (step.type == StepType::ModifyConfig) {
        verifyConfigStepRules(cur, lastExtract, plan.variables, &res);
        res.elapsedMs = timer.elapsed();
        return res;
    }
    if (step.type == StepType::ExecuteSql) {
        verifySqlStepAssertion(cur, lastExtract, plan, &res);
        res.elapsedMs = timer.elapsed();
        return res;
    }

    QHash<QString, QString> laterWriterByTarget;
    QString simExtract = (step.type == StepType::ExtractArchive)
        ? resolveStepPath(step.targetPath, lastExtract)
        : lastExtract;
    for (int j = flatStepIndex + 1; j < flat.size(); ++j) {
        const FlattenedStep &later = flat.at(j);
        if (!later.effectiveEnabled)
            continue;
        QVector<TargetMapping> laterMaps;
        if (collectStepMappings(later.step, simExtract, &laterMaps, nullptr)) {
            for (const TargetMapping &m : laterMaps)
                laterWriterByTarget.insert(m.targetPath, later.hierarchyNo);
        }
        if (later.step.type == StepType::ExtractArchive)
            simExtract = resolveStepPath(later.step.targetPath, simExtract);
    }

    QVector<TargetMapping> mappings;
    QString err;
    if (!collectStepMappings(step, lastExtract, &mappings, &err)) {
        VerifyItem item;
        item.sourcePath = resolveStepPath(step.sourcePath, lastExtract);
        item.targetPath = resolveStepPath(step.targetPath, lastExtract);
        item.sourceStepIndex = flatStepIndex;
        item.sourceHierarchyNo = cur.hierarchyNo;
        item.sourceGroupPath = cur.groupPath;
        item.sourceStepName = step.name;
        item.status = VerifyItemStatus::Error;
        item.detail = err;
        res.items.append(item);
        res.errorCount = 1;
        res.elapsedMs = timer.elapsed();
        return res;
    }

    for (const TargetMapping &m : mappings) {
        if (isCanceled && isCanceled())
            break;
        VerifyItem item;
        item.targetPath = m.targetPath;
        item.sourcePath = m.sourcePath;
        item.sourceStepIndex = flatStepIndex;
        item.sourceHierarchyNo = cur.hierarchyNo;
        item.sourceGroupPath = cur.groupPath;
        item.sourceStepName = step.name;

        const QFileInfo dstFi(m.targetPath);
        if (!dstFi.exists() && !dstFi.isSymLink()) {
            item.status = VerifyItemStatus::Missing;
            item.detail = QStringLiteral("目标文件不存在");
            ++res.missingCount;
            res.items.append(item);
            continue;
        }

        bool dstOk = false;
        item.actualDigest = computeDigestOrLink(m.targetPath, &item.actualSize, &dstOk);
        if (m.fromArchive) {
            item.expectedDigest = QStringLiteral("(解压存在)");
            if (dstOk) {
                item.status = VerifyItemStatus::Pass;
                item.detail = QStringLiteral("解压文件已落盘");
                ++res.passCount;
            } else {
                item.status = VerifyItemStatus::Error;
                item.detail = QStringLiteral("无法读取目标文件");
                ++res.errorCount;
            }
        } else {
            bool srcOk = false;
            item.expectedDigest = computeDigestOrLink(m.sourcePath, &item.expectedSize, &srcOk);
            if (!srcOk || !dstOk) {
                item.status = VerifyItemStatus::Error;
                item.detail = QStringLiteral("无法读取源或目标文件");
                ++res.errorCount;
            } else if (item.actualDigest == item.expectedDigest) {
                item.status = VerifyItemStatus::Pass;
                item.detail = QStringLiteral("MD5 完全一致");
                ++res.passCount;
            } else {
                item.status = VerifyItemStatus::Mismatch;
                if (laterWriterByTarget.contains(m.targetPath)) {
                    item.detail = QStringLiteral("MD5 不一致（注意：可能已被步骤 #%1 覆盖，建议使用全量校验）")
                                      .arg(laterWriterByTarget.value(m.targetPath));
                } else {
                    item.detail = QStringLiteral("MD5 不一致");
                }
                ++res.mismatchCount;
            }
        }
        res.items.append(item);
    }

    res.elapsedMs = timer.elapsed();
    return res;
}

QString formatVerifyReport(const DeployPlan &plan, const VerifyResult &result)
{
    QString out;
    QTextStream ts(&out);
    const int activeTotal = result.passCount + result.mismatchCount + result.missingCount + result.errorCount;
    const double pct = activeTotal > 0 ? (100.0 * result.passCount / activeTotal) : 100.0;

    ts << QStringLiteral("# 平台部署结果校验报告\n");
    ts << QStringLiteral("部署方案：%1\n").arg(plan.name);
    ts << QStringLiteral("校验模式：%1\n")
              .arg(result.isFullVerify
                       ? QStringLiteral("全量校验（含跨步骤覆盖推演）")
                       : QStringLiteral("单步校验（步骤 #%1）")
                             .arg(result.targetHierarchyNo.isEmpty()
                                      ? QString::number(result.targetStepIndex + 1)
                                      : result.targetHierarchyNo));
    ts << QStringLiteral("校验时间：%1\n")
              .arg(result.timestamp.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")));
    ts << QStringLiteral("汇总统计：总计 %1 项，通过 %2 项（%3%），不一致 %4 项，缺失 %5 项，已覆盖 %6 项，错误 %7 项，耗时 %8 ms\n\n")
              .arg(result.items.size())
              .arg(result.passCount)
              .arg(QString::number(pct, 'f', 1))
              .arg(result.mismatchCount)
              .arg(result.missingCount)
              .arg(result.overriddenCount)
              .arg(result.errorCount)
              .arg(result.elapsedMs);
    ts << QStringLiteral("来源步骤\t目标路径\t预期MD5\t实际MD5\t结论\t说明\n");
    for (const VerifyItem &it : result.items) {
        const QString no = it.sourceHierarchyNo.isEmpty()
            ? QString::number(it.sourceStepIndex + 1)
            : it.sourceHierarchyNo;
        ts << QStringLiteral("#%1 %2\t%3\t%4\t%5\t%6\t%7\n")
                  .arg(no,
                       it.sourceStepName,
                       it.targetPath,
                       it.expectedDigest.isEmpty() ? QStringLiteral("-") : it.expectedDigest,
                       it.actualDigest.isEmpty() ? QStringLiteral("-") : it.actualDigest,
                       verifyStatusName(it.status),
                       it.detail);
    }
    return out;
}

bool createSampleDeployPlan(const QString &dataDir, DeployPlan *outPlan, QString *error)
{
    const QString root = QDir(dataDir).filePath(QStringLiteral("sample_deploy"));
    const QString pkgSrc = QDir(root).filePath(QStringLiteral("pkg_src"));
    const QString archivePath = QDir(root).filePath(QStringLiteral("a.tar.gz"));
    const QString extractDir = QDir(root).filePath(QStringLiteral("extracted"));
    const QString targetVar = QDir(root).filePath(QStringLiteral("target/var"));
    const QString targetFiles = QDir(root).filePath(QStringLiteral("target/files"));

    QDir(root).removeRecursively();
    if (!QDir().mkpath(pkgSrc + QStringLiteral("/dirA/bin"))
        || !QDir().mkpath(pkgSrc + QStringLiteral("/dirB"))) {
        if (error)
            *error = QStringLiteral("无法创建示例目录：%1").arg(pkgSrc);
        return false;
    }

    auto writeText = [](const QString &path, const QString &text, bool executable = false) {
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return false;
        f.write(text.toUtf8());
        f.close();
        if (executable)
            QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner
                                            | QFileDevice::ReadGroup | QFileDevice::ExeGroup);
        return true;
    };

    if (!writeText(pkgSrc + QStringLiteral("/dirA/app.conf"),
                   QStringLiteral("# 基础包配置\nversion = 1.0\nmode = base\n"))
        || !writeText(pkgSrc + QStringLiteral("/dirA/bin/worker.sh"),
                      QStringLiteral("#!/bin/sh\necho 'tengwangge worker ok'\n"), true)
        || !writeText(pkgSrc + QStringLiteral("/dirB/app.conf"),
                      QStringLiteral("# 补丁包配置（覆盖 dirA 同名 app.conf）\nversion = 2.0\nmode = patched\n"))
        || !writeText(pkgSrc + QStringLiteral("/dirB/extra.dat"),
                      QStringLiteral("patch_payload = 20261128\n"))
        || !writeText(pkgSrc + QStringLiteral("/fileA.ini"),
                      QStringLiteral("[Node]\nhost = klmy1-mmi1\nrole = master\n"))) {
        if (error)
            *error = QStringLiteral("写入示例安装包源文件失败");
        return false;
    }

    QByteArray stdOut, stdErr;
    bool canceled = false;
    if (!runProcessWithCancel(QStringLiteral("tar"),
                              {QStringLiteral("-czf"), archivePath, QStringLiteral("-C"), pkgSrc, QStringLiteral(".")},
                              {}, &stdOut, &stdErr, &canceled, error)) {
        return false;
    }

    DeployPlan plan;
    plan.id = QStringLiteral("sample-plan");
    plan.name = QStringLiteral("平台升级演示方案（含同名覆盖）");
    plan.description = QStringLiteral("在隔离目录中演示：解压 a.tar.gz -> 拷贝 dirA -> 拷贝 dirB 覆盖同名 app.conf -> 拷贝 fileA.ini，可直接体验全量/单步执行与覆盖推演 MD5 校验。");
    plan.stopOnError = true;
    plan.autoBackup = true;
    plan.variables = {
        PlanVariable{QStringLiteral("NODE_HOST"), QStringLiteral("klmy1-dd3"), QStringLiteral("目标节点主机名")},
        PlanVariable{QStringLiteral("APP_PORT"), QStringLiteral("8080"), QStringLiteral("服务监听端口")}
    };

    DeployStep s1;
    s1.id = QStringLiteral("s1");
    s1.name = QStringLiteral("解压总安装包 a.tar.gz");
    s1.type = StepType::ExtractArchive;
    s1.sourcePath = archivePath;
    s1.targetPath = extractDir;
    s1.note = QStringLiteral("解压后后续步骤可用 ${EXTRACT_DIR} 引用解压目录");

    DeployStep s2;
    s2.id = QStringLiteral("s2");
    s2.name = QStringLiteral("拷贝基础目录 dirA");
    s2.type = StepType::CopyDirectory;
    s2.sourcePath = QStringLiteral("${EXTRACT_DIR}/dirA");
    s2.targetPath = targetVar;
    s2.dirCopyMode = DirCopyMode::MergeContents;
    s2.note = QStringLiteral("合并拷贝 app.conf 与 bin/worker.sh（保留 +x 权限）");

    DeployStep s3;
    s3.id = QStringLiteral("s3");
    s3.name = QStringLiteral("拷贝补丁目录 dirB");
    s3.type = StepType::CopyDirectory;
    s3.sourcePath = QStringLiteral("${EXTRACT_DIR}/dirB");
    s3.targetPath = targetVar;
    s3.dirCopyMode = DirCopyMode::MergeContents;
    s3.note = QStringLiteral("覆盖同名 app.conf 并新增 extra.dat，用于验证全量覆盖推演校验");

    DeployStep s4;
    s4.id = QStringLiteral("s4");
    s4.name = QStringLiteral("拷贝节点配置 fileA.ini");
    s4.type = StepType::CopyFile;
    s4.sourcePath = QStringLiteral("${EXTRACT_DIR}/fileA.ini");
    s4.targetPath = targetFiles + QLatin1Char('/');
    s4.note = QStringLiteral("拷贝单文件到目标目录");

    DeployStep g1;
    g1.id = QStringLiteral("g1");
    g1.name = QStringLiteral("大流程1：安装包解压准备");
    g1.type = StepType::Group;
    g1.note = QStringLiteral("解压总安装包至临时工作目录");
    g1.children = {s1};

    DeployStep g2;
    g2.id = QStringLiteral("g2");
    g2.name = QStringLiteral("大流程2：程序与补丁目录分发");
    g2.type = StepType::Group;
    g2.note = QStringLiteral("先部署基础目录，再部署补丁目录（演示同名覆盖）");
    g2.children = {s2, s3};

    DeployStep g3;
    g3.id = QStringLiteral("g3");
    g3.name = QStringLiteral("大流程3：节点专有文件落盘");
    g3.type = StepType::Group;
    g3.note = QStringLiteral("拷贝主机专有配置文件");
    g3.children = {s4};

    DeployStep s5;
    s5.id = QStringLiteral("s5");
    s5.name = QStringLiteral("修改节点配置 fileA.ini");
    s5.type = StepType::ModifyConfig;
    s5.targetPath = QDir(targetFiles).filePath(QStringLiteral("fileA.ini"));
    s5.configRules = {
        ConfigModifyRule{true, ConfigFileFormat::Ini, ConfigModifyAction::SetOrAdd,
                         QStringLiteral("Node"), QStringLiteral("host"), QStringLiteral("${NODE_HOST}"),
                         QStringLiteral("使用方案变量替换为目标主机名"), QString()},
        ConfigModifyRule{true, ConfigFileFormat::Ini, ConfigModifyAction::SetOrAdd,
                         QStringLiteral("Node"), QStringLiteral("port"), QStringLiteral("${APP_PORT}"),
                         QStringLiteral("新增监听端口参数"), QString()}
    };
    s5.note = QStringLiteral("演示结构化 INI 配置修改（原样保留注释，支持 Diff 预览与回退）");

    DeployStep s6;
    s6.id = QStringLiteral("s6");
    s6.name = QStringLiteral("同步节点主机名至 app.conf");
    s6.type = StepType::ModifyConfig;
    s6.targetPath = QDir(targetVar).filePath(QStringLiteral("app.conf"));
    s6.configRules = {
        ConfigModifyRule{true, ConfigFileFormat::KeyValue, ConfigModifyAction::SetOrAdd,
                         QString(), QStringLiteral("node_host"), QStringLiteral("${NODE_HOST}"),
                         QStringLiteral("与 fileA.ini 共享同一 ${NODE_HOST} 变量，触发跨文件一致性校验"), QString()}
    };
    s6.note = QStringLiteral("多配置文件共享同一 ${NODE_HOST} 参数，结果校验页自动交叉核验一致性");

    DeployStep g4;
    g4.id = QStringLiteral("g4");
    g4.name = QStringLiteral("大流程4：多配置文件联动修改");
    g4.type = StepType::Group;
    g4.note = QStringLiteral("使用方案级共享变量批量修改多份配置文件并做跨文件一致性校验");
    g4.children = {s5, s6};

    // 准备数据库示例脚本目录（SQLite3 零依赖真实建表/插数/校验/回退，同时预置达梦 DM8 disql 模板数据源）
    const QString sqlDir = QDir(root).filePath(QStringLiteral("sql_scripts"));
    QDir().mkpath(sqlDir);
    const QString sql01 = QDir(sqlDir).filePath(QStringLiteral("01_init_schema.sql"));
    const QString sql02 = QDir(sqlDir).filePath(QStringLiteral("02_seed_node.sql"));
    const QString sqlRollback = QDir(sqlDir).filePath(QStringLiteral("rollback_drop.sql"));
    const QString sampleDbPath = QDir(root).filePath(QStringLiteral("sample_platform.db"));
    writeText(sql01, QStringLiteral(
                         "CREATE TABLE IF NOT EXISTS t_deploy_nodes (\n"
                         "    id INTEGER PRIMARY KEY AUTOINCREMENT,\n"
                         "    host TEXT NOT NULL,\n"
                         "    port INTEGER NOT NULL\n"
                         ");\n"));
    writeText(sql02, QStringLiteral(
                         "DELETE FROM t_deploy_nodes WHERE host='${NODE_HOST}';\n"
                         "INSERT INTO t_deploy_nodes(host, port) VALUES ('${NODE_HOST}', ${APP_PORT});\n"));
    writeText(sqlRollback, QStringLiteral("DROP TABLE IF EXISTS t_deploy_nodes;\n"));

    DbConnectionProfile sqliteProf;
    sqliteProf.id = QStringLiteral("db-sample-sqlite");
    sqliteProf.name = QStringLiteral("演示轻量库 (SQLite3)");
    sqliteProf.engine = DbEngineType::Sqlite3;
    sqliteProf.database = sampleDbPath;
    sqliteProf.charset = QStringLiteral("UTF-8");

    DbConnectionProfile dmTemplate;
    dmTemplate.id = QStringLiteral("db-dm8-template");
    dmTemplate.name = QStringLiteral("达梦 DM8 主库模板 (disql)");
    dmTemplate.engine = DbEngineType::DamengDisql;
    dmTemplate.host = QStringLiteral("127.0.0.1");
    dmTemplate.port = 5236;
    dmTemplate.database = QStringLiteral("SYSDBA");
    dmTemplate.username = QStringLiteral("SYSDBA");
    dmTemplate.charset = QStringLiteral("UTF-8");

    plan.dbProfiles = {sqliteProf, dmTemplate};

    DeployStep s7;
    s7.id = QStringLiteral("s7");
    s7.name = QStringLiteral("执行数据库初始化与节点登记 SQL");
    s7.type = StepType::ExecuteSql;
    s7.dbProfileId = sqliteProf.id;
    s7.sqlScripts = {
        SqlScriptItem{true, sql01, QString(), QStringLiteral("建表 DDL")},
        SqlScriptItem{true, sql02, QString(), QStringLiteral("写入节点主机与端口（使用方案变量）")}
    };
    s7.sqlExpandVars = true;
    s7.sqlStopOnError = true;
    s7.sqlRollbackScript = sqlRollback;
    s7.sqlVerifyQuery = QStringLiteral("SELECT COUNT(*) FROM t_deploy_nodes WHERE host='${NODE_HOST}' AND port=${APP_PORT};");
    s7.sqlVerifyExpected = QStringLiteral("1");
    s7.note = QStringLiteral("演示批量 SQL 按序执行、执行后 SQL 断言校验与配对回退脚本（现场可切换为达梦 DM8 disql 或 Shell 脚本）");

    DeployStep g5;
    g5.id = QStringLiteral("g5");
    g5.name = QStringLiteral("大流程5：数据库脚本升级与校验");
    g5.type = StepType::Group;
    g5.note = QStringLiteral("支持达梦 disql、金仓 ksql、Shell/disql 包装脚本与 SQLite 演示");
    g5.children = {s7};

    plan.steps = {g1, g2, g3, g4, g5};
    if (outPlan)
        *outPlan = plan;
    return true;
}

namespace {

QString masterCsvEscape(const QString &s)
{
    if (s.contains(QLatin1Char(',')) || s.contains(QLatin1Char('"'))
        || s.contains(QLatin1Char('\n')) || s.contains(QLatin1Char('\r'))) {
        QString escaped = s;
        escaped.replace(QLatin1Char('"'), QStringLiteral("\"\""));
        return QLatin1Char('"') + escaped + QLatin1Char('"');
    }
    return s;
}

QStringList masterCsvSplitLine(const QString &line)
{
    QStringList out;
    QString cur;
    bool inQuote = false;
    for (int i = 0; i < line.size(); ++i) {
        const QChar ch = line.at(i);
        if (inQuote) {
            if (ch == QLatin1Char('"')) {
                if (i + 1 < line.size() && line.at(i + 1) == QLatin1Char('"')) {
                    cur.append(QLatin1Char('"'));
                    ++i;
                } else {
                    inQuote = false;
                }
            } else {
                cur.append(ch);
            }
        } else {
            if (ch == QLatin1Char('"')) {
                inQuote = true;
            } else if (ch == QLatin1Char(',')) {
                out.append(cur);
                cur.clear();
            } else {
                cur.append(ch);
            }
        }
    }
    out.append(cur);
    return out;
}

QString masterCsvFormatCode(ConfigFileFormat fmt)
{
    switch (fmt) {
    case ConfigFileFormat::Ini:
        return QStringLiteral("ini");
    case ConfigFileFormat::KeyValue:
        return QStringLiteral("kv");
    case ConfigFileFormat::HostsMapping:
        return QStringLiteral("hosts");
    case ConfigFileFormat::Xml:
        return QStringLiteral("xml");
    case ConfigFileFormat::BatchTemplate:
        return QStringLiteral("batch");
    case ConfigFileFormat::TextReplace:
        return QStringLiteral("replace");
    case ConfigFileFormat::RegexReplace:
        return QStringLiteral("regex");
    }
    return QStringLiteral("ini");
}

ConfigFileFormat parseMasterCsvFormat(const QString &raw, const QString &targetPath)
{
    const QString s = raw.trimmed().toLower();
    if (s.isEmpty()) {
        const QString p = targetPath.trimmed().toLower();
        if (p.endsWith(QStringLiteral(".xml")))
            return ConfigFileFormat::Xml;
        if (p.endsWith(QStringLiteral("/hosts")) || p == QStringLiteral("hosts"))
            return ConfigFileFormat::HostsMapping;
        if (p.endsWith(QStringLiteral(".properties")) || p.endsWith(QStringLiteral(".env")))
            return ConfigFileFormat::KeyValue;
        return ConfigFileFormat::Ini;
    }
    if (s == QStringLiteral("kv") || s.contains(QStringLiteral("key")) || s.contains(QStringLiteral("键值")))
        return ConfigFileFormat::KeyValue;
    if (s.contains(QStringLiteral("host")))
        return ConfigFileFormat::HostsMapping;
    if (s.contains(QStringLiteral("xml")))
        return ConfigFileFormat::Xml;
    if (s.contains(QStringLiteral("batch")) || s.contains(QStringLiteral("template"))
        || s.contains(QStringLiteral("批量")) || s.contains(QStringLiteral("模板")))
        return ConfigFileFormat::BatchTemplate;
    if (s.contains(QStringLiteral("regex")) || s.contains(QStringLiteral("正则")))
        return ConfigFileFormat::RegexReplace;
    if (s.contains(QStringLiteral("replace")) || s.contains(QStringLiteral("text")) || s.contains(QStringLiteral("文本")))
        return ConfigFileFormat::TextReplace;
    return ConfigFileFormat::Ini;
}

QString masterCsvActionCode(ConfigModifyAction act)
{
    switch (act) {
    case ConfigModifyAction::SetOrAdd:
        return QStringLiteral("set");
    case ConfigModifyAction::UpdateOnly:
        return QStringLiteral("update");
    case ConfigModifyAction::DeleteKey:
        return QStringLiteral("delete");
    case ConfigModifyAction::InsertComment:
        return QStringLiteral("comment");
    }
    return QStringLiteral("set");
}

ConfigModifyAction parseMasterCsvAction(const QString &raw)
{
    const QString s = raw.trimmed().toLower();
    if (s.contains(QStringLiteral("update")) || s.contains(QStringLiteral("仅修改")))
        return ConfigModifyAction::UpdateOnly;
    if (s.contains(QStringLiteral("del")) || s.contains(QStringLiteral("删除")))
        return ConfigModifyAction::DeleteKey;
    if (s.contains(QStringLiteral("comment")) || s.contains(QStringLiteral("注释")))
        return ConfigModifyAction::InsertComment;
    return ConfigModifyAction::SetOrAdd;
}

bool parseMasterCsvEnabled(const QString &raw)
{
    const QString s = raw.trimmed().toLower();
    if (s == QStringLiteral("0") || s == QStringLiteral("false") || s == QStringLiteral("no")
        || s == QStringLiteral("否") || s == QStringLiteral("禁用") || s == QStringLiteral("停用")) {
        return false;
    }
    return true;
}

void collectMasterConfigRowsRecursive(const QVector<DeployStep> &nodes,
                                      const QString &groupPath,
                                      QVector<MasterConfigRow> *out)
{
    for (const DeployStep &st : nodes) {
        if (st.isGroup()) {
            const QString nextGroup = groupPath.isEmpty()
                ? st.name.trimmed()
                : (groupPath + QStringLiteral(" / ") + st.name.trimmed());
            collectMasterConfigRowsRecursive(st.children, nextGroup, out);
            continue;
        }
        if (st.type != StepType::ModifyConfig)
            continue;
        for (const ConfigModifyRule &r : st.configRules) {
            MasterConfigRow row;
            row.groupPath = groupPath;
            row.stepName = st.name;
            row.targetPath = st.targetPath;
            row.runAsUser = st.runAsUser;
            row.configEncoding = st.configEncoding;
            row.rule = r;
            out->append(row);
        }
    }
}

void removeAllModifyConfigStepsRecursive(QVector<DeployStep> *nodes)
{
    for (int i = nodes->size() - 1; i >= 0; --i) {
        if ((*nodes)[i].isGroup()) {
            removeAllModifyConfigStepsRecursive(&(*nodes)[i].children);
        } else if ((*nodes)[i].type == StepType::ModifyConfig) {
            nodes->removeAt(i);
        }
    }
}

DeployStep *findModifyStepRecursive(QVector<DeployStep> *nodes,
                                    const QString &curGroupPath,
                                    const QString &wantGroupPath,
                                    const QString &wantTarget,
                                    const QString &wantStepName,
                                    bool exactGroupAndName)
{
    for (DeployStep &st : *nodes) {
        if (st.isGroup()) {
            const QString nextGroup = curGroupPath.isEmpty()
                ? st.name.trimmed()
                : (curGroupPath + QStringLiteral(" / ") + st.name.trimmed());
            if (DeployStep *hit = findModifyStepRecursive(&st.children, nextGroup, wantGroupPath,
                                                          wantTarget, wantStepName, exactGroupAndName)) {
                return hit;
            }
            continue;
        }
        if (st.type != StepType::ModifyConfig)
            continue;
        if (st.targetPath.trimmed() != wantTarget)
            continue;
        if (!exactGroupAndName)
            return &st;
        if (curGroupPath == wantGroupPath
            && (wantStepName.isEmpty() || st.name.trimmed() == wantStepName)) {
            return &st;
        }
    }
    return nullptr;
}

QVector<DeployStep> *findOrCreateGroupChildren(QVector<DeployStep> *rootSteps, const QString &groupPath)
{
    QStringList parts;
    for (const QString &seg : groupPath.split(QLatin1Char('/'), Qt::SkipEmptyParts)) {
        const QString t = seg.trimmed();
        if (!t.isEmpty())
            parts.append(t);
    }
    if (parts.isEmpty()) {
        // 优先归入已有的“配置”大流程组，否则新建顶层组“配置文件修改”
        for (DeployStep &st : *rootSteps) {
            if (st.isGroup() && st.name.contains(QStringLiteral("配置")))
                return &st.children;
        }
        parts.append(QStringLiteral("配置文件修改"));
    }

    QVector<DeployStep> *curList = rootSteps;
    for (const QString &seg : parts) {
        DeployStep *matched = nullptr;
        for (DeployStep &st : *curList) {
            if (st.isGroup() && st.name.trimmed() == seg) {
                matched = &st;
                break;
            }
        }
        if (!matched) {
            DeployStep grp;
            grp.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
            grp.name = seg;
            grp.type = StepType::Group;
            grp.enabled = true;
            curList->append(grp);
            matched = &curList->last();
        }
        curList = &matched->children;
    }
    return curList;
}

} // namespace

QVector<MasterConfigRow> extractAllConfigRows(const DeployPlan &plan)
{
    QVector<MasterConfigRow> out;
    collectMasterConfigRowsRecursive(plan.steps, QString(), &out);
    return out;
}

bool exportAllConfigsToCsv(const QVector<MasterConfigRow> &rows, const QString &filePath,
                           const QString &encoding, QString *error)
{
    QStringList lines;
    lines.append(QStringLiteral("流程组,步骤名称,目标文件,执行用户,文件编码,启用,格式,操作,节/路径,键/属性/主机名,新值/IP/注释,附加注释,备注"));
    for (const MasterConfigRow &row : rows) {
        QString keyOut = row.rule.key;
        QString valOut = row.rule.value;
        if (row.rule.format == ConfigFileFormat::BatchTemplate) {
            keyOut.replace(QLatin1Char('\n'), QStringLiteral("\\n"));
            valOut.replace(QLatin1Char('\n'), QStringLiteral("\\n"));
        }
        QStringList cols;
        cols << masterCsvEscape(row.groupPath)
             << masterCsvEscape(row.stepName)
             << masterCsvEscape(row.targetPath)
             << masterCsvEscape(row.runAsUser)
             << masterCsvEscape(row.configEncoding)
             << (row.rule.enabled ? QStringLiteral("1") : QStringLiteral("0"))
             << masterCsvFormatCode(row.rule.format)
             << masterCsvActionCode(row.rule.action)
             << masterCsvEscape(row.rule.section)
             << masterCsvEscape(keyOut)
             << masterCsvEscape(valOut)
             << masterCsvEscape(row.rule.comment)
             << masterCsvEscape(row.rule.note);
        lines.append(cols.join(QLatin1Char(',')));
    }
    const QString text = lines.join(QStringLiteral("\r\n")) + QStringLiteral("\r\n");
    const QString enc = encoding.trimmed().isEmpty() ? QStringLiteral("UTF-8-BOM") : encoding;
    const QByteArray bytes = encodeTextWithEncoding(text, enc);

    QFile f(filePath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error)
            *error = QStringLiteral("无法写入总配置 CSV 文件：%1（%2）").arg(filePath, f.errorString());
        return false;
    }
    if (f.write(bytes) != bytes.size()) {
        if (error)
            *error = QStringLiteral("写入总配置 CSV 文件失败：%1").arg(filePath);
        return false;
    }
    return true;
}

bool exportMasterConfigTemplateCsv(const QString &filePath, const QString &encoding, QString *error)
{
    QVector<MasterConfigRow> sample;

    MasterConfigRow r1;
    r1.groupPath = QStringLiteral("阶段2：配置文件修改");
    r1.stepName = QStringLiteral("修改达梦参数 dm.ini");
    r1.targetPath = QStringLiteral("/opt/dmdbms/data/DAMENG/dm.ini");
    r1.runAsUser = QStringLiteral("dmdba");
    r1.rule = ConfigModifyRule{true, ConfigFileFormat::Ini, ConfigModifyAction::SetOrAdd,
                               QStringLiteral("DM"), QStringLiteral("PORT_NUM"), QStringLiteral("5236"),
                               QStringLiteral("修改数据库端口"), QStringLiteral("# 达梦服务监听端口")};
    sample.append(r1);

    MasterConfigRow r2;
    r2.groupPath = QStringLiteral("阶段2：配置文件修改");
    r2.stepName = QStringLiteral("修改应用配置 app.conf");
    r2.targetPath = QStringLiteral("/opt/app/conf/app.conf");
    r2.rule = ConfigModifyRule{true, ConfigFileFormat::KeyValue, ConfigModifyAction::SetOrAdd,
                               QString(), QStringLiteral("server.ip"), QStringLiteral("${NODE_HOST}"),
                               QStringLiteral("使用方案级共享变量"), QString()};
    sample.append(r2);

    MasterConfigRow r3;
    r3.groupPath = QStringLiteral("阶段2：配置文件修改");
    r3.stepName = QStringLiteral("配置主机名映射 /etc/hosts");
    r3.targetPath = QStringLiteral("/etc/hosts");
    r3.runAsUser = QStringLiteral("root");
    r3.rule = ConfigModifyRule{true, ConfigFileFormat::HostsMapping, ConfigModifyAction::SetOrAdd,
                               QStringLiteral("\t"), QStringLiteral("db-master"), QStringLiteral("${NODE_HOST}"),
                               QStringLiteral("IP<TAB>主机名映射"), QStringLiteral("# 平台集群节点")};
    sample.append(r3);

    MasterConfigRow r4;
    r4.groupPath = QStringLiteral("阶段2：配置文件修改");
    r4.stepName = QStringLiteral("修改 Tomcat server.xml");
    r4.targetPath = QStringLiteral("/opt/app/tomcat/conf/server.xml");
    r4.rule = ConfigModifyRule{true, ConfigFileFormat::Xml, ConfigModifyAction::SetOrAdd,
                               QStringLiteral("Server/Service/Connector[protocol=\"HTTP/1.1\"]"),
                               QStringLiteral("@port"), QStringLiteral("${APP_PORT}"),
                               QStringLiteral("多层级 XML 属性修改示例"), QString()};
    sample.append(r4);

    MasterConfigRow r5;
    r5.groupPath = QStringLiteral("阶段2：配置文件修改");
    r5.stepName = QStringLiteral("修改应用配置 app.conf");
    r5.targetPath = QStringLiteral("/opt/app/conf/app.conf");
    r5.rule = ConfigModifyRule{true, ConfigFileFormat::KeyValue, ConfigModifyAction::InsertComment,
                               QString(), QString(), QStringLiteral("# 平台部署自动配置段"),
                               QStringLiteral("独立注释行示例"), QString()};
    sample.append(r5);

    return exportAllConfigsToCsv(sample, filePath, encoding, error);
}

bool importAllConfigsFromCsv(const QString &filePath, const QString &encoding,
                             QVector<MasterConfigRow> *outRows, QString *error)
{
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QStringLiteral("无法读取总配置 CSV 文件：%1（%2）").arg(filePath, f.errorString());
        return false;
    }
    const QByteArray raw = f.readAll();
    const QString text = decodeBytesWithEncoding(raw, encoding);
    const QStringList lines = text.split(QRegularExpression(QStringLiteral("\\r?\\n")), Qt::SkipEmptyParts);

    QVector<MasterConfigRow> parsed;
    for (int i = 0; i < lines.size(); ++i) {
        const QString rawLine = lines.at(i);
        if (rawLine.trimmed().isEmpty())
            continue;
        const QStringList cols = masterCsvSplitLine(rawLine);
        if (cols.size() < 3)
            continue;
        // 自动跳过表头行
        if (i == 0 && (cols.at(0).contains(QStringLiteral("流程组"))
                       || cols.at(0).trimmed().compare(QStringLiteral("group"), Qt::CaseInsensitive) == 0
                       || cols.at(2).contains(QStringLiteral("目标文件"))
                       || cols.at(2).trimmed().compare(QStringLiteral("target"), Qt::CaseInsensitive) == 0)) {
            continue;
        }
        auto colAt = [&cols](int idx) -> QString {
            return (idx >= 0 && idx < cols.size()) ? cols.at(idx) : QString();
        };

        MasterConfigRow row;
        row.groupPath = colAt(0).trimmed();
        row.stepName = colAt(1).trimmed();
        row.targetPath = colAt(2).trimmed();
        row.runAsUser = colAt(3).trimmed();
        row.configEncoding = colAt(4).trimmed();
        if (row.targetPath.isEmpty())
            continue;

        row.rule.enabled = parseMasterCsvEnabled(colAt(5));
        row.rule.format = parseMasterCsvFormat(colAt(6), row.targetPath);
        row.rule.action = parseMasterCsvAction(colAt(7));
        row.rule.section = colAt(8);
        row.rule.key = colAt(9);
        row.rule.value = colAt(10);
        row.rule.comment = colAt(11);
        row.rule.note = colAt(12);
        parsed.append(row);
    }

    if (parsed.isEmpty()) {
        if (error)
            *error = QStringLiteral("CSV 中未解析到有效的配置修改规则（至少需包含「目标文件」列）");
        return false;
    }
    if (outRows)
        *outRows = parsed;
    return true;
}

void applyMasterConfigRowsToPlan(DeployPlan *plan, const QVector<MasterConfigRow> &rows,
                                 bool replaceAllConfigSteps,
                                 int *outUpdatedSteps, int *outCreatedSteps)
{
    if (!plan)
        return;

    struct StepBucket
    {
        QString groupPath;
        QString stepName;
        QString targetPath;
        QString runAsUser;
        QString configEncoding;
        QVector<ConfigModifyRule> rules;
    };

    QVector<StepBucket> buckets;
    QHash<QString, int> bucketIndex;
    for (const MasterConfigRow &row : rows) {
        const QString target = row.targetPath.trimmed();
        if (target.isEmpty())
            continue;
        const QString grp = row.groupPath.trimmed();
        const QString sName = row.stepName.trimmed().isEmpty()
            ? QStringLiteral("修改 %1").arg(QFileInfo(target).fileName())
            : row.stepName.trimmed();
        const QString key = grp + QLatin1Char('\x1f') + target + QLatin1Char('\x1f') + sName;
        auto it = bucketIndex.constFind(key);
        if (it == bucketIndex.constEnd()) {
            StepBucket b;
            b.groupPath = grp;
            b.stepName = sName;
            b.targetPath = target;
            b.runAsUser = row.runAsUser.trimmed();
            b.configEncoding = row.configEncoding.trimmed();
            b.rules.append(row.rule);
            bucketIndex.insert(key, buckets.size());
            buckets.append(b);
        } else {
            StepBucket &b = buckets[it.value()];
            if (b.runAsUser.isEmpty() && !row.runAsUser.trimmed().isEmpty())
                b.runAsUser = row.runAsUser.trimmed();
            if (b.configEncoding.isEmpty() && !row.configEncoding.trimmed().isEmpty())
                b.configEncoding = row.configEncoding.trimmed();
            b.rules.append(row.rule);
        }
    }

    QHash<QString, QString> savedPasswords;
    std::function<void(const QVector<DeployStep> &)> collectPasswords = [&](const QVector<DeployStep> &nodes) {
        for (const DeployStep &st : nodes) {
            if (st.isGroup()) {
                collectPasswords(st.children);
            } else if (st.type == StepType::ModifyConfig && !st.runAsPassword.isEmpty()) {
                savedPasswords.insert(st.targetPath.trimmed(), st.runAsPassword);
            }
        }
    };
    collectPasswords(plan->steps);

    if (replaceAllConfigSteps)
        removeAllModifyConfigStepsRecursive(&plan->steps);

    int updated = 0;
    int created = 0;
    for (const StepBucket &b : buckets) {
        DeployStep *existing = nullptr;
        if (!replaceAllConfigSteps) {
            existing = findModifyStepRecursive(&plan->steps, QString(), b.groupPath,
                                               b.targetPath, b.stepName, true);
            if (!existing) {
                existing = findModifyStepRecursive(&plan->steps, QString(), b.groupPath,
                                                   b.targetPath, b.stepName, false);
            }
        }
        if (existing) {
            existing->name = b.stepName;
            existing->targetPath = b.targetPath;
            existing->runAsUser = b.runAsUser;
            existing->configEncoding = b.configEncoding;
            existing->configRules = b.rules;
            ++updated;
        } else {
            DeployStep st;
            st.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
            st.name = b.stepName;
            st.type = StepType::ModifyConfig;
            st.enabled = true;
            st.targetPath = b.targetPath;
            st.runAsUser = b.runAsUser;
            st.runAsPassword = savedPasswords.value(b.targetPath);
            st.configEncoding = b.configEncoding;
            st.configRules = b.rules;
            QVector<DeployStep> *parentChildren = findOrCreateGroupChildren(&plan->steps, b.groupPath);
            parentChildren->append(st);
            ++created;
        }
    }

    if (outUpdatedSteps)
        *outUpdatedSteps = updated;
    if (outCreatedSteps)
        *outCreatedSteps = created;
}

} // namespace dep
} // namespace tw
