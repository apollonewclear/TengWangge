#include "tools/deploy/deploy_engine_internal.h"

#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QSaveFile>
#include <QSet>
#include <QUuid>

#ifdef Q_OS_UNIX
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace tw {
namespace dep {

using namespace internal;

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

} // namespace dep
} // namespace tw
