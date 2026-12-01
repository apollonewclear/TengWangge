#include "tools/deploy/deploy_engine.h"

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
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QTextStream>
#include <QUuid>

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

// 以指定系统用户执行 shell 命令：优先通过 POSIX PTY 调用 su（支持 root 密码且不依赖 sudoers），
// 若 su 认证失败则自动回退尝试 sudo -S -u <user>（支持当前用户的 sudo 密码）。
bool runShellAsUser(const QString &user, const QString &password, const QString &shellCmd,
                    const std::function<bool()> &isCanceled,
                    QByteArray *stdOut, QByteArray *stdErr,
                    bool *wasCanceled, QString *error)
{
#ifdef Q_OS_UNIX
    QByteArray suOut;
    int suCode = 0;
    QString suErr;
    if (runSuViaPty(user, password, shellCmd, isCanceled, &suOut, wasCanceled, &suCode, &suErr)) {
        if (stdOut)
            *stdOut = suOut;
        return true;
    }
    if (wasCanceled && *wasCanceled) {
        if (error)
            *error = suErr;
        return false;
    }

    // 若 su 认证失败，回退尝试 sudo -S -k -p "" -u <user>
    QProcess proc;
    proc.start(QStringLiteral("sudo"),
               {QStringLiteral("-S"), QStringLiteral("-k"), QStringLiteral("-p"), QString(),
                QStringLiteral("-u"), user, QStringLiteral("--"),
                QStringLiteral("sh"), QStringLiteral("-c"), shellCmd});
    if (!proc.waitForStarted(5000)) {
        if (error)
            *error = suErr;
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
        const QString sudoMsg = QString::fromLocal8Bit(errBuf).trimmed();
        *error = suErr + (sudoMsg.isEmpty() ? QString() : QStringLiteral(" | sudo回退失败：%1").arg(sudoMsg));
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
            rArr.append(ro);
        }
        o.insert(QStringLiteral("configRules"), rArr);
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
    s.type = (t >= 0 && t <= 6) ? static_cast<StepType>(t) : StepType::ExtractArchive;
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
        r.format = (fmt >= 0 && fmt <= 3) ? static_cast<ConfigFileFormat>(fmt) : ConfigFileFormat::Ini;
        const int act = ro.value(QStringLiteral("action")).toInt(0);
        r.action = (act >= 0 && act <= 2) ? static_cast<ConfigModifyAction>(act) : ConfigModifyAction::SetOrAdd;
        r.section = ro.value(QStringLiteral("section")).toString();
        r.key = ro.value(QStringLiteral("key")).toString();
        r.value = ro.value(QStringLiteral("value")).toString();
        r.note = ro.value(QStringLiteral("note")).toString();
        s.configRules.append(r);
    }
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
    }
    return QStringLiteral("INI / CONF");
}

QString configActionName(ConfigModifyAction action)
{
    switch (action) {
    case ConfigModifyAction::SetOrAdd: return QStringLiteral("修改/新增");
    case ConfigModifyAction::UpdateOnly: return QStringLiteral("仅修改已有");
    case ConfigModifyAction::DeleteKey: return QStringLiteral("删除项");
    }
    return QStringLiteral("修改/新增");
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

} // namespace

QVector<ConfigKeyEntry> inspectConfigFileKeys(const QString &filePath, QString *error)
{
    QVector<ConfigKeyEntry> entries;
    QFile f(filePath);
    if (!f.exists() || !f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QStringLiteral("无法读取配置文件：%1").arg(filePath);
        return entries;
    }
    const QString text = QString::fromUtf8(f.readAll());
    const QStringList lines = text.split(QLatin1Char('\n'));
    QString curSec;
    for (QString line : lines) {
        if (line.endsWith(QLatin1Char('\r')))
            line.chop(1);
        const QString trimmed = line.trimmed();
        QString sec;
        if (parseIniSectionHeader(trimmed, &sec)) {
            curSec = sec;
            continue;
        }
        QString k, v;
        if (parseKeyValueLine(line, &k, &v, nullptr, nullptr))
            entries.append(ConfigKeyEntry{curSec, k, v});
    }
    return entries;
}

ConfigPreviewResult previewConfigModification(const QString &targetFilePath,
                                              const QVector<ConfigModifyRule> &rules,
                                              const QString &lastExtractDir,
                                              const QVector<PlanVariable> &planVars)
{
    ConfigPreviewResult res;
    const QString resolvedPath = resolveStepPath(targetFilePath, lastExtractDir, planVars);
    QFile f(resolvedPath);
    if (!f.exists() || !f.open(QIODevice::ReadOnly)) {
        res.error = QStringLiteral("目标配置文件不存在或不可读：%1").arg(resolvedPath);
        return res;
    }
    const QString rawText = QString::fromUtf8(f.readAll());
    f.close();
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
        const QString expandedKey = rule.key.trimmed();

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
                // SetOrAdd：不存在则新增
                const QString newLine = QStringLiteral("%1 = %2").arg(expandedKey, expandedVal);
                if (checkSection) {
                    if (secHeaderLine >= 0) {
                        lines.insert(secLastContentLine + 1, newLine);
                    } else {
                        if (!lines.isEmpty() && !lines.last().trimmed().isEmpty())
                            lines.append(QString());
                        lines.append(QStringLiteral("[%1]").arg(expandedSec));
                        lines.append(newLine);
                    }
                } else {
                    lines.append(newLine);
                }
                ++res.appliedRuleCount;
                res.changeDetails.append(QStringLiteral("新增 %1%2 = %3")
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

    QString simulatedExtractDir;
    bool hasEarlierExtract = false;
    for (const FlattenedStep &fs : flat) {
        if (!fs.effectiveEnabled)
            continue;
        const DeployStep &s = fs.step;
        const QString prefix = QStringLiteral("步骤 #%1 (%2)").arg(fs.hierarchyNo, s.name);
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
            int enabledRules = 0;
            for (int ri = 0; ri < s.configRules.size(); ++ri) {
                const ConfigModifyRule &r = s.configRules.at(ri);
                if (!r.enabled)
                    continue;
                ++enabledRules;
                if ((r.format == ConfigFileFormat::Ini || r.format == ConfigFileFormat::KeyValue)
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
    const QVector<PlanVariable> &planVars)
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
    if (step.type != StepType::CreateDirectory && step.type != StepType::ModifyConfig)
        log(QStringLiteral("源路径：%1").arg(src));
    log(QStringLiteral("目标路径：%1").arg(dst));

    if (step.type == StepType::ModifyConfig) {
        const ConfigPreviewResult prev = previewConfigModification(dst, step.configRules, lastExtractDir, planVars);
        if (!prev.ok) {
            rec.state = StepRunState::Failed;
            rec.errorMessage = prev.error;
            rec.summary = prev.error;
            log(QStringLiteral("失败：%1").arg(prev.error));
            rec.elapsedMs = timer.elapsed();
            rec.endTime = QDateTime::currentDateTime();
            return rec;
        }

        // 先备份原配置文件，确保单步/全部回退可原样还原（含注释与权限）
        QString bakPath;
        QString err;
        if (!backupExistingTarget(dst, stepBackupRoot, &bakPath, &err)) {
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
            if (step.runAsPassword.isEmpty()) {
                rec.state = StepRunState::Failed;
                rec.errorMessage = QStringLiteral("指定以用户 %1 执行，但未输入密码").arg(step.runAsUser.trimmed());
                rec.summary = rec.errorMessage;
                log(QStringLiteral("失败：%1").arg(rec.errorMessage));
                rec.elapsedMs = timer.elapsed();
                rec.endTime = QDateTime::currentDateTime();
                return rec;
            }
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
            tf.write(prev.afterText.toUtf8());
            tf.close();
            const QString cmd = QStringLiteral("cp -f %1 %2 && rm -f %1")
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
            sf.write(prev.afterText.toUtf8());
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

    for (int i = record->rollbackEntries.size() - 1; i >= 0; --i) {
        const FileRollbackEntry &e = record->rollbackEntries.at(i);
        const QFileInfo curFi(e.targetPath);
        if (e.existedBefore) {
            if (e.backupPath.isEmpty() || (!QFileInfo::exists(e.backupPath) && !QFileInfo(e.backupPath).isSymLink())) {
                ++warnCount;
                log(QStringLiteral("警告：未找到原文件备份，跳过恢复 %1（请确保开启“覆盖前备份”）").arg(e.targetPath));
                continue;
            }
            if (curFi.exists() || curFi.isSymLink())
                QFile::remove(e.targetPath);
            const QFileInfo bakFi(e.backupPath);
            if (!curFi.dir().exists())
                curFi.dir().mkpath(QStringLiteral("."));
            bool ok = false;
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
            if (ok) {
                ++restoredCount;
            } else {
                ++warnCount;
                log(QStringLiteral("恢复失败：%1 <- %2").arg(e.targetPath, e.backupPath));
            }
        } else {
            if (curFi.exists() || curFi.isSymLink()) {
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
    QFile f(targetPath);
    const bool fileOk = f.exists() && f.open(QIODevice::ReadOnly);
    const QString content = fileOk ? QString::fromUtf8(f.readAll()) : QString();
    if (fileOk)
        f.close();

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
            item.status = VerifyItemStatus::Missing;
            item.expectedDigest = expVal;
            item.detail = QStringLiteral("目标配置文件不存在：%1").arg(targetPath);
            ++res->missingCount;
            res->items.append(item);
            continue;
        }

        if (r.format == ConfigFileFormat::Ini || r.format == ConfigFileFormat::KeyValue) {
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
    QString lastExtractDir;

    for (const FlattenedStep &fs : flat) {
        if (isCanceled && isCanceled())
            break;
        if (!fs.effectiveEnabled)
            continue;
        const DeployStep &s = fs.step;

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
                         QStringLiteral("使用方案变量替换为目标主机名")},
        ConfigModifyRule{true, ConfigFileFormat::Ini, ConfigModifyAction::SetOrAdd,
                         QStringLiteral("Node"), QStringLiteral("port"), QStringLiteral("${APP_PORT}"),
                         QStringLiteral("新增监听端口参数")}
    };
    s5.note = QStringLiteral("演示结构化 INI 配置修改（原样保留注释，支持 Diff 预览与回退）");

    DeployStep g4;
    g4.id = QStringLiteral("g4");
    g4.name = QStringLiteral("大流程4：配置文件参数修改");
    g4.type = StepType::Group;
    g4.note = QStringLiteral("使用方案级变量批量修改部署后的配置文件");
    g4.children = {s5};

    plan.steps = {g1, g2, g3, g4};
    if (outPlan)
        *outPlan = plan;
    return true;
}

} // namespace dep
} // namespace tw
