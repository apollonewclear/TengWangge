#pragma once

#include <QDateTime>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>

namespace tw {
namespace dep {

// ============================================================================
// 1. 部署流程配置模型（支持未来按枚举平滑扩展新流程类型）
// ============================================================================

enum class StepType
{
    ExtractArchive = 0, // 解压缩（.tar.gz / .tgz / .tar / .tar.bz2 / .tar.xz / .zip）
    CopyDirectory = 1,  // 目录拷贝（支持合并内容 / 连同源目录名拷贝）
    CopyFile = 2        // 单文件拷贝
};

enum class DirCopyMode
{
    MergeContents = 0, // 将源目录内的文件和子目录合并拷入目标目录（cp -a src/. dst/）
    IncludeSelf = 1    // 连同源目录名一起拷入目标目录（cp -a src dst/）
};

enum class StepRunState
{
    Pending = 0,
    Running = 1,
    Success = 2,
    Failed = 3,
    Skipped = 4,
    Canceled = 5
};

struct DeployStep
{
    QString id;
    QString name;
    StepType type = StepType::ExtractArchive;
    bool enabled = true;
    QString sourcePath; // 压缩包路径 / 源目录 / 源文件（支持 ${EXTRACT_DIR} 变量）
    QString targetPath; // 解压目标目录 / 目标目录 / 目标文件或目录
    DirCopyMode dirCopyMode = DirCopyMode::MergeContents;
    bool overwrite = true;
    QString note;
};

struct DeployPlan
{
    QString id;
    QString name;
    QString description;
    bool stopOnError = true;
    bool autoBackup = true;
    QVector<DeployStep> steps;
};

struct StepExecutionRecord
{
    int stepIndex = -1;
    QString stepId;
    QString stepName;
    StepType type = StepType::ExtractArchive;
    StepRunState state = StepRunState::Pending;
    QDateTime startTime;
    QDateTime endTime;
    qint64 elapsedMs = 0;
    int filesProcessed = 0;
    QString summary;
    QString errorMessage;
    QStringList logs;
};

// ============================================================================
// 2. 校验结果模型（支持全量 Last-Writer-Wins 覆盖推演与单步校验）
// ============================================================================

enum class VerifyItemStatus
{
    Pass = 0,       // 校验通过（MD5 / 软链接目标一致，或解压文件存在）
    Mismatch = 1,   // MD5 或软链接目标不一致
    Missing = 2,    // 目标文件不存在
    Overridden = 3, // 已被后续步骤的同名目标文件覆盖（不计为失败）
    Error = 4       // 源文件缺失或无法读取
};

struct VerifyItem
{
    QString targetPath;
    QString sourcePath;
    int sourceStepIndex = -1;       // 0-based
    QString sourceStepName;
    int overriddenByStepIndex = -1; // 0-based，仅 Overridden 状态有效
    QString expectedDigest;         // 32 位 MD5、"symlink:<target>" 或 "(解压存在)"
    QString actualDigest;
    qint64 expectedSize = 0;
    qint64 actualSize = 0;
    VerifyItemStatus status = VerifyItemStatus::Pass;
    QString detail;
};

struct VerifyResult
{
    bool isFullVerify = true;
    int targetStepIndex = -1;
    QDateTime timestamp;
    qint64 elapsedMs = 0;
    QVector<VerifyItem> items;
    int passCount = 0;
    int mismatchCount = 0;
    int missingCount = 0;
    int overriddenCount = 0;
    int errorCount = 0;
};

// ============================================================================
// 3. 辅助文案、变量解析与持久化
// ============================================================================

QString stepTypeName(StepType type);
QString stepRunStateName(StepRunState state);
QString dirCopyModeName(DirCopyMode mode);
QString verifyStatusName(VerifyItemStatus status);

// 解析 ${EXTRACT_DIR} 变量。
QString resolveStepPath(const QString &rawPath, const QString &lastExtractDir);
// 计算执行到 targetStepIndex 之前最近一次解压步骤的目标目录。
QString findExtractDirBeforeStep(const DeployPlan &plan, int targetStepIndex);
// 根据源路径、目标路径与拷贝模式计算实际落盘的目标文件路径（单文件或目录拷贝预览）。
QString resolveFileCopyTarget(const QString &srcFile, const QString &dstPath);

// 方案列表持久化（<dataDir>/deploy/plans.json，权限 0600）。
QVector<DeployPlan> loadDeployPlans(const QString &dataDir);
bool saveDeployPlans(const QString &dataDir, const QVector<DeployPlan> &plans,
                     QString *error = nullptr);
bool exportPlanToFile(const DeployPlan &plan, const QString &filePath, QString *error = nullptr);
bool importPlanFromFile(const QString &filePath, DeployPlan *outPlan, QString *error = nullptr);

// ============================================================================
// 4. 校验摘要、安全解压、拷贝与执行引擎
// ============================================================================

// 计算文件 32 位小写 MD5（软链接返回 "symlink:<target>"）。
QString computeDigestOrLink(const QString &path, qint64 *outSize = nullptr, bool *ok = nullptr);

// 列出压缩包内普通文件/软链接相对路径，并拦截 ../ 路径穿越。
bool listArchiveEntries(const QString &archivePath, QStringList *entries, QString *error = nullptr);

// 执行前预检，返回问题清单（空列表表示通过）。
QStringList preflightCheck(const DeployPlan &plan);

// 执行单个步骤（自动处理 ${EXTRACT_DIR}、保留权限与软链接、可选备份）。
StepExecutionRecord executeStep(
    const DeployStep &step,
    int stepIndex,
    const QString &lastExtractDir,
    const QString &backupRoot,
    const std::function<bool()> &isCanceled = {},
    const std::function<void(const QString &line)> &onLog = {});

// 全量校验（按步骤顺序推演跨步骤覆盖，仅校验最终胜出文件 MD5，旧版本标 Overridden）。
VerifyResult verifyFullPlan(const DeployPlan &plan,
                            const std::function<bool()> &isCanceled = {});

// 单步校验（核对指定步骤的源 -> 目标，若后续步骤存在同名覆盖则给出明确提示）。
VerifyResult verifySingleStep(const DeployPlan &plan, int stepIndex,
                              const std::function<bool()> &isCanceled = {});

// 导出文本格式校验报告。
QString formatVerifyReport(const DeployPlan &plan, const VerifyResult &result);

// 在隔离数据目录创建完整的 4 步可运行演示方案（含真实 a.tar.gz 与同名覆盖场景）。
bool createSampleDeployPlan(const QString &dataDir, DeployPlan *outPlan, QString *error = nullptr);

} // namespace dep
} // namespace tw
