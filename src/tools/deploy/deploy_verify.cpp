#include "tools/deploy/deploy_engine_internal.h"

#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QHash>
#include <QPair>
#include <QRegularExpression>
#include <QSet>
#include <QTextStream>

namespace tw {
namespace dep {

using namespace internal;

namespace {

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

} // namespace dep
} // namespace tw
