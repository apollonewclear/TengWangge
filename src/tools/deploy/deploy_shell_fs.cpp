#include "tools/deploy/deploy_engine_internal.h"

#include "core/process_env.h"

#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QMutexLocker>
#include <QProcess>
#include <QSet>
#include <QStandardPaths>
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

using namespace internal;

namespace {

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

namespace internal {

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
                                 const QString &encoding,
                                 QByteArray *outRawBytes,
                                 QString *outDetectedEncoding)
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

} // namespace internal

using namespace internal;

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

QString resolveFileCopyTarget(const QString &srcFile, const QString &dstPath)
{
    const QString trimmedDst = dstPath.trimmed();
    const QFileInfo dstFi(trimmedDst);
    if (trimmedDst.endsWith(QLatin1Char('/')) || dstFi.isDir())
        return QDir(trimmedDst).filePath(QFileInfo(srcFile).fileName());
    return trimmedDst;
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

} // namespace dep
} // namespace tw
