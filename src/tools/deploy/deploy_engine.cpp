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
#include <QProcess>
#include <QSaveFile>
#include <QSet>
#include <QTextStream>
#include <QUuid>

namespace tw {
namespace dep {
namespace {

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
    while (!proc.waitForFinished(120)) {
        if (isCanceled && isCanceled()) {
            proc.terminate();
            if (!proc.waitForFinished(1000))
                proc.kill();
            if (wasCanceled)
                *wasCanceled = true;
            return false;
        }
    }
    if (stdOut)
        *stdOut = proc.readAllStandardOutput();
    if (stdErr)
        *stdErr = proc.readAllStandardError();
    if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
        if (error) {
            const QString errTxt = QString::fromLocal8Bit(stdErr ? *stdErr : QByteArray()).trimmed();
            *error = QStringLiteral("命令 %1 执行失败（退出码 %2）%3")
                         .arg(program)
                         .arg(proc.exitCode())
                         .arg(errTxt.isEmpty() ? QString() : QStringLiteral("：%1").arg(errTxt));
        }
        return false;
    }
    return true;
}

bool backupExistingTarget(const QString &targetPath, const QString &backupRoot, QString *error)
{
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
        return true;
    }
    if (!QFile::copy(targetPath, backupPath)) {
        if (error)
            *error = QStringLiteral("备份原文件失败：%1 -> %2").arg(targetPath, backupPath);
        return false;
    }
    QFile::setPermissions(backupPath, dstInfo.permissions());
    return true;
}

bool copySingleFilePreservingMeta(const QString &srcPath, const QString &dstPath,
                                  bool overwrite, const QString &backupRoot,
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

    if (dstInfo.exists() || dstInfo.isSymLink()) {
        if (!overwrite)
            return true;
        if (!backupExistingTarget(dstPath, backupRoot, error))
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
        return true;
    }

    if (!QFile::copy(srcPath, dstPath)) {
        if (error)
            *error = QStringLiteral("拷贝文件失败：%1 -> %2").arg(srcPath, dstPath);
        return false;
    }
    QFile::setPermissions(dstPath, srcInfo.permissions());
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
    o.insert(QStringLiteral("overwrite"), s.overwrite);
    o.insert(QStringLiteral("note"), s.note);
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
    s.type = (t >= 0 && t <= 2) ? static_cast<StepType>(t) : StepType::ExtractArchive;
    s.enabled = o.value(QStringLiteral("enabled")).toBool(true);
    s.sourcePath = o.value(QStringLiteral("sourcePath")).toString();
    s.targetPath = o.value(QStringLiteral("targetPath")).toString();
    const int m = o.value(QStringLiteral("dirCopyMode")).toInt(0);
    s.dirCopyMode = (m == 1) ? DirCopyMode::IncludeSelf : DirCopyMode::MergeContents;
    s.overwrite = o.value(QStringLiteral("overwrite")).toBool(true);
    s.note = o.value(QStringLiteral("note")).toString();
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

QString stepTypeName(StepType type)
{
    switch (type) {
    case StepType::ExtractArchive: return QStringLiteral("解压缩");
    case StepType::CopyDirectory: return QStringLiteral("目录拷贝");
    case StepType::CopyFile: return QStringLiteral("文件拷贝");
    }
    return QStringLiteral("未知");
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
    }
    return QStringLiteral("未知");
}

QString dirCopyModeName(DirCopyMode mode)
{
    switch (mode) {
    case DirCopyMode::MergeContents: return QStringLiteral("合并目录内容");
    case DirCopyMode::IncludeSelf: return QStringLiteral("连同源目录名");
    }
    return QStringLiteral("合并目录内容");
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

QString resolveStepPath(const QString &rawPath, const QString &lastExtractDir)
{
    QString out = rawPath.trimmed();
    const bool hadTrailingSlash = out.size() > 1 && out.endsWith(QLatin1Char('/'));
    if (!lastExtractDir.isEmpty())
        out.replace(QStringLiteral("${EXTRACT_DIR}"), lastExtractDir);
    out = normalizeCleanPath(out);
    if (hadTrailingSlash && !out.endsWith(QLatin1Char('/')))
        out.append(QLatin1Char('/'));
    return out;
}

QString findExtractDirBeforeStep(const DeployPlan &plan, int targetStepIndex)
{
    QString lastExtract;
    const int limit = qMin(targetStepIndex, plan.steps.size());
    for (int i = 0; i < limit; ++i) {
        const DeployStep &s = plan.steps.at(i);
        if (s.enabled && s.type == StepType::ExtractArchive && !s.targetPath.trimmed().isEmpty())
            lastExtract = resolveStepPath(s.targetPath, lastExtract);
    }
    return lastExtract;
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

bool listArchiveEntries(const QString &archivePath, QStringList *entries, QString *error)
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
                               {}, &stdOut, &stdErr, &canceled, error)
        : runProcessWithCancel(QStringLiteral("tar"), {QStringLiteral("-tf"), archivePath},
                               {}, &stdOut, &stdErr, &canceled, error);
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

QStringList preflightCheck(const DeployPlan &plan)
{
    QStringList issues;
    if (plan.steps.isEmpty()) {
        issues.append(QStringLiteral("当前部署方案尚未配置任何步骤。"));
        return issues;
    }

    QString simulatedExtractDir;
    bool hasEarlierExtract = false;
    for (int i = 0; i < plan.steps.size(); ++i) {
        const DeployStep &s = plan.steps.at(i);
        if (!s.enabled)
            continue;
        const QString prefix = QStringLiteral("步骤 #%1 (%2)").arg(i + 1).arg(s.name);
        if (s.sourcePath.trimmed().isEmpty()) {
            issues.append(QStringLiteral("%1：源路径不能为空").arg(prefix));
            continue;
        }
        if (s.targetPath.trimmed().isEmpty()) {
            issues.append(QStringLiteral("%1：目标路径不能为空").arg(prefix));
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
            if (s.type == StepType::CopyDirectory) {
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
    int stepIndex,
    const QString &lastExtractDir,
    const QString &backupRoot,
    const std::function<bool()> &isCanceled,
    const std::function<void(const QString &line)> &onLog)
{
    StepExecutionRecord rec;
    rec.stepIndex = stepIndex;
    rec.stepId = step.id;
    rec.stepName = step.name;
    rec.type = step.type;
    rec.startTime = QDateTime::currentDateTime();

    auto log = [&](const QString &msg) {
        const QString line = QStringLiteral("[%1] %2")
                                 .arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")), msg);
        rec.logs.append(line);
        if (onLog)
            onLog(line);
    };

    if (!step.enabled) {
        rec.state = StepRunState::Skipped;
        rec.endTime = QDateTime::currentDateTime();
        rec.summary = QStringLiteral("步骤已禁用，跳过执行");
        log(rec.summary);
        return rec;
    }

    QElapsedTimer timer;
    timer.start();
    const QString src = resolveStepPath(step.sourcePath, lastExtractDir);
    const QString dst = resolveStepPath(step.targetPath, lastExtractDir);
    log(QStringLiteral("开始执行 #%1 [%2] %3").arg(stepIndex + 1).arg(stepTypeName(step.type), step.name));
    log(QStringLiteral("源路径：%1").arg(src));
    log(QStringLiteral("目标路径：%1").arg(dst));

    if (step.type == StepType::ExtractArchive) {
        QStringList entries;
        QString err;
        if (!listArchiveEntries(src, &entries, &err)) {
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

    if (step.type == StepType::CopyDirectory) {
        const QFileInfo srcFi(src);
        if (!srcFi.exists() || !srcFi.isDir()) {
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
        if (!QDir().mkpath(effectiveDstRoot)) {
            rec.state = StepRunState::Failed;
            rec.errorMessage = QStringLiteral("无法创建目标目录：%1").arg(effectiveDstRoot);
            rec.summary = rec.errorMessage;
            log(QStringLiteral("失败：%1").arg(rec.errorMessage));
            rec.elapsedMs = timer.elapsed();
            rec.endTime = QDateTime::currentDateTime();
            return rec;
        }

        const QDir srcRoot(src);
        const QDir dstRoot(effectiveDstRoot);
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
            if (!copySingleFilePreservingMeta(fi.filePath(), targetFile, step.overwrite, backupRoot, &err)) {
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
    QString err;
    if (!copySingleFilePreservingMeta(src, targetFile, step.overwrite, backupRoot, &err)) {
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

VerifyResult verifyFullPlan(const DeployPlan &plan, const std::function<bool()> &isCanceled)
{
    QElapsedTimer timer;
    timer.start();

    VerifyResult res;
    res.isFullVerify = true;
    res.timestamp = QDateTime::currentDateTime();

    // 记录每个目标路径当前胜出的索引（items 向量下标），实现 Last-Writer-Wins 覆盖推演。
    QHash<QString, int> activeIndexByTarget;
    QString lastExtractDir;

    for (int i = 0; i < plan.steps.size(); ++i) {
        if (isCanceled && isCanceled())
            break;
        const DeployStep &s = plan.steps.at(i);
        if (!s.enabled)
            continue;

        QVector<TargetMapping> mappings;
        QString err;
        if (!collectStepMappings(s, lastExtractDir, &mappings, &err)) {
            VerifyItem item;
            item.sourcePath = resolveStepPath(s.sourcePath, lastExtractDir);
            item.targetPath = resolveStepPath(s.targetPath, lastExtractDir);
            item.sourceStepIndex = i;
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
                prev.overriddenByStepIndex = i;
                prev.detail = QStringLiteral("已被步骤 #%1 (%2) 的同名文件覆盖").arg(i + 1).arg(s.name);
            }

            VerifyItem item;
            item.targetPath = m.targetPath;
            item.sourcePath = m.sourcePath;
            item.sourceStepIndex = i;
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

    res.elapsedMs = timer.elapsed();
    return res;
}

VerifyResult verifySingleStep(const DeployPlan &plan, int stepIndex,
                              const std::function<bool()> &isCanceled)
{
    QElapsedTimer timer;
    timer.start();

    VerifyResult res;
    res.isFullVerify = false;
    res.targetStepIndex = stepIndex;
    res.timestamp = QDateTime::currentDateTime();

    if (stepIndex < 0 || stepIndex >= plan.steps.size()) {
        res.elapsedMs = timer.elapsed();
        return res;
    }

    const QString lastExtract = findExtractDirBeforeStep(plan, stepIndex);
    const DeployStep &step = plan.steps.at(stepIndex);

    // 预扫描后续步骤写入的目标路径，用于提示可能存在的同名覆盖。
    QHash<QString, int> laterWriterByTarget;
    QString simExtract = (step.type == StepType::ExtractArchive)
        ? resolveStepPath(step.targetPath, lastExtract)
        : lastExtract;
    for (int j = stepIndex + 1; j < plan.steps.size(); ++j) {
        const DeployStep &later = plan.steps.at(j);
        if (!later.enabled)
            continue;
        QVector<TargetMapping> laterMaps;
        if (collectStepMappings(later, simExtract, &laterMaps, nullptr)) {
            for (const TargetMapping &m : laterMaps)
                laterWriterByTarget.insert(m.targetPath, j);
        }
        if (later.type == StepType::ExtractArchive)
            simExtract = resolveStepPath(later.targetPath, simExtract);
    }

    QVector<TargetMapping> mappings;
    QString err;
    if (!collectStepMappings(step, lastExtract, &mappings, &err)) {
        VerifyItem item;
        item.sourcePath = resolveStepPath(step.sourcePath, lastExtract);
        item.targetPath = resolveStepPath(step.targetPath, lastExtract);
        item.sourceStepIndex = stepIndex;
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
        item.sourceStepIndex = stepIndex;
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
                    const int laterIdx = laterWriterByTarget.value(m.targetPath);
                    item.detail = QStringLiteral("MD5 不一致（注意：可能已被步骤 #%1 覆盖，建议使用全量校验）")
                                      .arg(laterIdx + 1);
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
                       : QStringLiteral("单步校验（步骤 #%1）").arg(result.targetStepIndex + 1));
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
        ts << QStringLiteral("#%1 %2\t%3\t%4\t%5\t%6\t%7\n")
                  .arg(it.sourceStepIndex + 1)
                  .arg(it.sourceStepName,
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

    plan.steps = {s1, s2, s3, s4};
    if (outPlan)
        *outPlan = plan;
    return true;
}

} // namespace dep
} // namespace tw
