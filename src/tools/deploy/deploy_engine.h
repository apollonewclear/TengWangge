#pragma once

#include <QDateTime>
#include <QMap>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>

namespace tw {
namespace dep {

// ============================================================================
// 1. 部署流程配置模型（支持任意多层嵌套：大流程/流程组 -> 子流程组 / 执行步骤）
// ============================================================================

enum class StepType
{
    ExtractArchive = 0, // 解压缩（.tar.gz / .tgz / .tar / .tar.bz2 / .tar.xz / .zip）
    CopyDirectory = 1,  // 目录拷贝（支持合并内容 / 连同源目录名拷贝）
    CopyFile = 2,       // 单文件拷贝
    Group = 3,          // 流程组 / 大流程（容器节点，可包含任意层子步骤或子流程组）
    MoveDirectory = 4,   // 目录迁移（mv，支持同盘原子迁移与跨分区属性保留迁移）
    CreateDirectory = 5, // 新建目录（mkdir -p，幂等递归创建，回退时仅安全删除本次新建空目录）
    ModifyConfig = 6,    // 配置修改（支持 INI/KV/文本/正则多规则批量修改、Diff 预览、逐项校验与事务回退）
    ExecuteSql = 7       // 数据库/SQL脚本执行（支持达梦 DM8 disql、人大金仓 ksql、Shell/disql 包装脚本、SQLite 与自定义 CLI）
};

enum class DbEngineType
{
    DamengDisql = 0,  // 达梦 DM8（disql /nolog + stdin CONN 隐藏密码 + WHENEVER SQLERROR EXIT）
    KingbaseKsql = 1, // 人大金仓（ksql + PGPASSWORD + ON_ERROR_STOP=1）
    ShellDisql = 2,   // Shell 脚本（.sh，自动注入 DM_HOME/DB_HOST/DB_PORT/DB_USER/DB_PWD 及全部方案变量）
    Sqlite3 = 3,      // SQLite3（轻量零依赖，便于单机与演示闭环）
    CustomCli = 4     // 自定义 CLI 命令模板（后续扩展 MySQL/PG/Oracle 等）
};

struct DbConnectionProfile
{
    QString id;
    QString name;
    DbEngineType engine = DbEngineType::DamengDisql;
    QString host = QStringLiteral("127.0.0.1");
    int port = 5236; // 达梦默认 5236，金仓默认 54321
    QString database; // 库名 / 模式名 / SQLite 文件路径
    QString username;
    QString password; // 仅内存会话态保存，绝不持久化写入 plans.json 或日志
    QString clientPath; // 可选：disql / ksql / sqlite3 绝对路径（留空则自动探测 $DM_HOME/bin/disql 与 PATH）
    QString charset = QStringLiteral("UTF-8");
    QString customCommandTemplate; // 仅 CustomCli：支持 {host} {port} {database} {user} {password} {script}
};

struct SqlScriptItem
{
    bool enabled = true;
    QString path;     // .sql 或 .sh 路径（支持 ${EXTRACT_DIR} 与 ${VAR}）
    QString encoding; // 留空自动检测（UTF-8 / GB18030）
    QString note;
};

enum class ConfigFileFormat
{
    Ini = 0,         // INI / CONF（[Section] + Key = Value，原样保留注释与顺序）
    KeyValue = 1,    // Key=Value（.properties / .env 等无节配置）
    TextReplace = 2, // 普通文本替换（.xml / .json / .yaml / .sh 等）
    RegexReplace = 3, // 正则表达式替换（支持捕获组）
    HostsMapping = 4, // /etc/hosts 等空白/TAB 分隔映射（左侧 IP + TAB + 右侧主机名）
    Xml = 5,          // 多层级 XML（支持 XPath 风格路径、属性条件 [id="x"]、序号 [2]、节点文本与 @属性修改）
    BatchTemplate = 6 // 批量模板生成（按清单数据与自增序号展开模板，支持 INI 按节合并或纯文本块追加）
};

enum class ConfigModifyAction
{
    SetOrAdd = 0,      // 存在则修改，不存在则新增（默认）
    UpdateOnly = 1,    // 仅修改已有项，不存在时报错
    DeleteKey = 2,     // 删除目标键或匹配项
    InsertComment = 3  // 插入独立注释行（幂等不重复插入，INI 格式支持插入到指定 [Section] 下）
};

struct ConfigModifyRule
{
    bool enabled = true;
    ConfigFileFormat format = ConfigFileFormat::Ini;
    ConfigModifyAction action = ConfigModifyAction::SetOrAdd;
    QString section; // Ini 为 [Section] 名；HostsMapping 为分隔符（空或 "\t" 表示 TAB）；Text/Regex 为查找串/正则
    QString key;     // Ini/KeyValue 为键名；HostsMapping 为主机名(右侧)；Text/Regex/InsertComment 留空
    QString value;   // Ini/KV/Text/Regex 为目标值；HostsMapping 为 IP 地址(左侧)；InsertComment 为注释内容
    QString note;
    QString comment; // 可选：新增/修改配置项时自动在其上方插入的注释行（若无 #/; 前缀自动补 "# "）
};

struct PlanVariable
{
    QString key;   // 变量名，如 HOST_IP、APP_PORT（引用方式：${HOST_IP}）
    QString value; // 变量值
    QString note;  // 说明
};

enum class DirCopyMode
{
    MergeContents = 0, // 将源目录内的文件和子目录合并拷入目标目录（cp -a src/. dst/）
    IncludeSelf = 1    // 连同源目录名一起拷入目标目录（cp -a src dst/，默认）
};

enum class StepErrorPolicy
{
    StopOnError = 0, // 遇错终止（默认）
    SkipOnError = 1  // 遇错跳过，继续执行后续流程
};

enum class StepRunState
{
    Pending = 0,
    Running = 1,
    Success = 2,
    Failed = 3,
    Skipped = 4,
    Canceled = 5,
    RolledBack = 6
};

struct DeployStep
{
    QString id;
    QString name;
    StepType type = StepType::ExtractArchive;
    bool enabled = true;
    QString sourcePath; // 压缩包路径 / 源目录 / 源文件（支持 ${EXTRACT_DIR} 变量）
    QString targetPath; // 解压目标目录 / 目标目录 / 目标文件或目录
    DirCopyMode dirCopyMode = DirCopyMode::IncludeSelf;
    StepErrorPolicy errorPolicy = StepErrorPolicy::StopOnError;
    bool overwrite = true;
    QString runAsUser;     // 指定执行用户（空或等于当前系统用户时免密直接执行，如 "root"）
    QString runAsPassword; // 仅内存会话态保存，绝不持久化写入 plans.json 或日志
    QVector<ConfigModifyRule> configRules; // 仅 type == StepType::ModifyConfig 时有效
    QString configEncoding; // 目标配置文件编码（空=自动识别并保持原编码；可选 UTF-8 / UTF-8-BOM / GB18030 / ISO-8859-1）
    // 以下仅 type == StepType::ExecuteSql 时有效
    QString dbProfileId;             // 关联的方案级数据库连接配置 id
    QVector<SqlScriptItem> sqlScripts; // 待按序执行的 .sql / .sh 脚本清单（支持自然版本号排序）
    bool sqlExpandVars = false;      // 是否在执行前替换脚本内的 ${VAR} 占位符（默认关闭以免影响 PL/SQL）
    bool sqlStopOnError = true;      // 多脚本中遇错即停（默认开启）
    QString sqlRollbackScript;       // 成对回退脚本路径（.sql 或 .sh，用于事务回退）
    QString sqlVerifyQuery;          // 执行后结果校验 SQL（如 SELECT COUNT(*) FROM ...）
    QString sqlVerifyExpected;       // 校验 SQL 预期包含/匹配的值（如 1）
    QString shellArgs;               // Shell 脚本模式下的附加命令行参数
    QString note;
    QVector<DeployStep> children; // 仅 type == StepType::Group 时有效，支持多层嵌套

    bool isGroup() const { return type == StepType::Group; }
    int leafCount() const;
};

struct DeployPlan
{
    QString id;
    QString name;
    QString description;
    bool stopOnError = true;
    bool autoBackup = true;
    QVector<PlanVariable> variables;          // 方案级环境变量（支持 ${KEY} 引用，多配置文件共享联动）
    QVector<DbConnectionProfile> dbProfiles;  // 方案级数据库连接配置（达梦/金仓/Shell/SQLite 等）
    QVector<DeployStep> steps;
};

// 展平后的可执行子步骤（保留层级编号与所属大流程路径，供执行、流程图与校验统一使用）。
struct FlattenedStep
{
    int flatIndex = 0;      // 0-based 全局执行序号
    QString hierarchyNo;    // 层级编号，如 "1.1"、"2.1"、"2.2"
    QString groupPath;      // 所属大流程名称路径，如 "阶段1：解压准备" 或 "大流程A / 子组B"
    QString topGroupName;   // 顶层大流程名称（用于流程图分组框）
    DeployStep step;        // 叶子步骤快照
    bool effectiveEnabled = true; // 自身及所有祖先流程组均启用时为 true
};

// 单文件回退记录：记录目标文件在步骤执行前是否存在及对应备份路径，支持按步精准逆序回退。
struct FileRollbackEntry
{
    QString targetPath;
    bool existedBefore = false;
    QString backupPath;
};

struct StepExecutionRecord
{
    int stepIndex = -1;
    QString hierarchyNo;
    QString groupPath;
    QString topGroupName;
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
    QString rollbackRootDir;
    QVector<FileRollbackEntry> rollbackEntries;
    QString movedFromPath; // 仅 MoveDirectory 原子迁移回退使用
    QString movedToPath;
    QStringList createdDirs; // 仅 CreateDirectory 精准回退使用（浅到深记录本次实际新建的目录层级）
    QString runAsUser;
    QString runAsPassword;
    // 仅 ExecuteSql 配对回退使用
    QString sqlRollbackScript;
    DbConnectionProfile sqlRollbackProfile;
    bool sqlRollbackExpandVars = false;
    QVector<PlanVariable> sqlRollbackPlanVars;

    bool canRollback() const
    {
        return (!rollbackEntries.isEmpty()
                || (!movedFromPath.isEmpty() && !movedToPath.isEmpty())
                || !createdDirs.isEmpty()
                || !sqlRollbackScript.isEmpty())
            && (state == StepRunState::Success || state == StepRunState::Failed || state == StepRunState::Canceled);
    }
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
    int sourceStepIndex = -1;       // 0-based flatIndex
    QString sourceHierarchyNo;      // 如 "2.1"
    QString sourceGroupPath;
    QString sourceStepName;
    int overriddenByStepIndex = -1; // 0-based flatIndex，仅 Overridden 状态有效
    QString overriddenByHierarchyNo;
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
    QString targetHierarchyNo;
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
// 3. 辅助文案、层级展平、变量解析与持久化
// ============================================================================

QString stepTypeName(StepType type);
QString stepRunStateName(StepRunState state);
QString dirCopyModeName(DirCopyMode mode);
QString errorPolicyName(StepErrorPolicy policy);
QString configFormatName(ConfigFileFormat fmt);
QString configActionName(ConfigModifyAction action);
QString dbEngineName(DbEngineType engine);
QString verifyStatusName(VerifyItemStatus status);

// 自然版本号比较与排序（使 V1.0.2.sql 排在 V1.0.10.sql 前面）。
int naturalCompare(const QString &a, const QString &b);
QStringList naturalSortStrings(QStringList list);

// 统计方案级环境变量在各个配置修改/SQL步骤中的跨文件引用位置。
QMap<QString, QStringList> collectPlanVariableUsage(const DeployPlan &plan);

// 数据库客户端自动探测（$DM_HOME/bin/disql、/opt/dmdbms/bin/disql、PATH 等）、目录扫描与高危 SQL 风险检测。
QString detectDbClientPath(DbEngineType engine, const QString &configuredPath = QString());
QStringList scanSqlDirectory(const QString &dirPath, bool includeShell = false, bool recursive = false);
QStringList scanSqlRiskWarnings(const QString &filePath);
bool hasDamengDisqlError(const QString &output);
bool testDbConnection(const DbConnectionProfile &profile,
                      const QVector<PlanVariable> &planVars,
                      QString *messageOut = nullptr);
bool executeSqlQueryForVerify(const DbConnectionProfile &profile,
                              const QString &query,
                              const QVector<PlanVariable> &planVars,
                              QString *outValue,
                              QString *outError = nullptr);

// 获取当前系统登录用户名（如 nusp），以及判断指定用户是否为当前免密用户、查询文件属主与写权限。
QString currentSystemUser();
bool isCurrentSystemUser(const QString &user);
QString fileOwnerName(const QString &path);
bool isFileWritableByCurrentUser(const QString &path);

// 深度克隆节点（含大流程下全部嵌套子节点），为所有克隆节点重新分配唯一 id。
DeployStep cloneStepWithNewIds(const DeployStep &step, bool appendCopySuffix = true);

// 将多层树形方案展平为有序可执行叶子步骤列表。
QVector<FlattenedStep> flattenPlanSteps(const DeployPlan &plan);
int countPlanLeafSteps(const DeployPlan &plan);

// 解析 ${EXTRACT_DIR} 及方案级环境变量 ${VAR}。
QString resolveStepPath(const QString &rawPath, const QString &lastExtractDir,
                        const QVector<PlanVariable> &planVars = {});
QString expandPlanVariables(const QString &rawText, const QString &lastExtractDir,
                            const QVector<PlanVariable> &planVars);
// 计算执行到 flatStepIndex 之前最近一次解压步骤的目标目录。
QString findExtractDirBeforeStep(const DeployPlan &plan, int flatStepIndex);
// 根据源路径、目标路径计算单文件拷贝实际落盘路径。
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

struct ArchiveInspectResult
{
    bool ok = false;
    int fileCount = 0;
    QStringList topLevelDirs;
    QStringList allSubDirs;
    QStringList topLevelFiles;
    QStringList allFiles;
    QString error;
};

struct ConfigKeyEntry
{
    QString section;
    QString key;
    QString currentValue;
};

struct ConfigPreviewResult
{
    bool ok = false;
    QString beforeText;
    QString afterText;
    QString detectedEncoding; // 实际读取/写入使用的编码（UTF-8 / UTF-8-BOM / GB18030 / ISO-8859-1）
    QByteArray beforeBytes;   // 原始字节（用于无损备份）
    QByteArray afterBytes;    // 按目标编码转换后的待落盘字节
    int appliedRuleCount = 0;
    QStringList changeDetails;
    QString error;
};

// 通用文本编解码辅助（支持 自动(UTF-8/BOM/GB18030)、UTF-8、UTF-8-BOM、GB18030/GBK、ISO-8859-1）。
QString decodeBytesWithEncoding(const QByteArray &raw, const QString &encoding = QString(),
                                QString *outDetectedEncoding = nullptr);
QByteArray encodeTextWithEncoding(const QString &text, const QString &encoding);

// 从已有 INI / Key-Value / Hosts 配置文件读取全部键，支持指定特权用户（如 root）读取 0600 文件及编码选择。
QVector<ConfigKeyEntry> inspectConfigFileKeys(const QString &filePath, QString *error = nullptr,
                                              const QString &runAsUser = QString(),
                                              const QString &runAsPassword = QString(),
                                              const QString &encoding = QString());
// 内存中推演配置修改结果（不落盘），供执行前并排 Diff 预览使用（支持特权用户读取与保编码写入）。
ConfigPreviewResult previewConfigModification(const QString &targetFilePath,
                                              const QVector<ConfigModifyRule> &rules,
                                              const QString &lastExtractDir = QString(),
                                              const QVector<PlanVariable> &planVars = {},
                                              const QString &runAsUser = QString(),
                                              const QString &runAsPassword = QString(),
                                              const QString &encoding = QString());
// 实时预览「批量模板生成」规则按清单与序号展开后的配置内容（供批量模板表单实时预览与引擎共用）。
QString renderBatchTemplatePreview(const QString &sectionOptions,
                                   const QString &itemsSpec,
                                   const QString &templateText,
                                   const QString &lastExtractDir = QString(),
                                   const QVector<PlanVariable> &planVars = {});

// 全方案「配置修改」总表行模型：将方案内所有 ModifyConfig 步骤及其全部规则扁平化，
// 支持在一个总表单或单张总 CSV 中集中查看、编辑、一键导出与一键导入。
struct MasterConfigRow
{
    QString groupPath;      // 所属流程组路径（如 "阶段2：配置文件修改" 或 "大流程 / 子组"，留空自动归组）
    QString stepName;       // 配置修改步骤名称（留空自动按文件名生成）
    QString targetPath;     // 目标配置文件路径（支持 ${VAR} / ${EXTRACT_DIR}）
    QString runAsUser;      // 指定执行用户（如 "root"，留空=当前用户）
    QString configEncoding; // 文件编码（空=自动保原编码，可选 UTF-8 / UTF-8-BOM / GB18030 / ISO-8859-1）
    ConfigModifyRule rule;  // 具体修改规则
};

// 提取方案中所有「配置修改」步骤的全部规则（保留树形流程组路径与顺序）。
QVector<MasterConfigRow> extractAllConfigRows(const DeployPlan &plan);
// 一键导出所有「配置修改」规则为总 CSV（支持 UTF-8-BOM / UTF-8 / GB18030）。
bool exportAllConfigsToCsv(const QVector<MasterConfigRow> &rows, const QString &filePath,
                           const QString &encoding = QStringLiteral("UTF-8-BOM"),
                           QString *error = nullptr);
// 导出带 INI / CONF / Hosts / XML / 注释示例的总 CSV 空白模板。
bool exportMasterConfigTemplateCsv(const QString &filePath,
                                   const QString &encoding = QStringLiteral("UTF-8-BOM"),
                                   QString *error = nullptr);
// 一键从总 CSV 读取全部「配置修改」规则（支持自动识别 UTF-8 / BOM / GB18030/GBK）。
bool importAllConfigsFromCsv(const QString &filePath, const QString &encoding,
                             QVector<MasterConfigRow> *outRows, QString *error = nullptr);
// 将总表行按（流程组 + 目标文件 + 步骤名）归组写回部署方案：
// - replaceAllConfigSteps == false：合并更新已有同目标文件的配置修改步骤，新增不存在的步骤；
// - replaceAllConfigSteps == true：替换方案内所有配置修改步骤（不影响解压、目录、SQL 等其他步骤）。
void applyMasterConfigRowsToPlan(DeployPlan *plan, const QVector<MasterConfigRow> &rows,
                                 bool replaceAllConfigSteps = false,
                                 int *outUpdatedSteps = nullptr,
                                 int *outCreatedSteps = nullptr);

QString computeDigestOrLink(const QString &path, qint64 *outSize = nullptr, bool *ok = nullptr);
bool listArchiveEntries(const QString &archivePath, QStringList *entries, QString *error = nullptr,
                        const std::function<bool()> &isCanceled = {});
// 仅查询内存缓存（0ms，不拉起 tar/unzip 子进程），未命中返回 false。
bool tryGetCachedArchiveLayout(const QString &archivePath, ArchiveInspectResult *out);
ArchiveInspectResult inspectArchiveLayout(const QString &archivePath,
                                          const std::function<bool()> &isCanceled = {});
// 校验目录是否允许被“删除解压”安全清理（拦截根目录与系统关键路径）。
bool isSafeCleanableDir(const QString &dirPath, QString *reason = nullptr);
QStringList preflightCheck(const DeployPlan &plan);

StepExecutionRecord executeStep(
    const DeployStep &step,
    int flatStepIndex,
    const QString &lastExtractDir,
    const QString &backupRoot,
    const std::function<bool()> &isCanceled = {},
    const std::function<void(const QString &line)> &onLog = {},
    const QString &hierarchyNo = QString(),
    const QString &groupPath = QString(),
    const QString &topGroupName = QString(),
    bool effectiveEnabled = true,
    const QVector<PlanVariable> &planVars = {},
    const QVector<DbConnectionProfile> &dbProfiles = {});

// 事务级单步回退：逆序恢复被覆盖的原有文件，并删除该步骤新增的文件及空目录。
bool rollbackStep(
    StepExecutionRecord *record,
    const std::function<void(const QString &line)> &onLog = {},
    QString *error = nullptr);

VerifyResult verifyFullPlan(const DeployPlan &plan,
                            const std::function<bool()> &isCanceled = {});

VerifyResult verifySingleStep(const DeployPlan &plan, int flatStepIndex,
                              const std::function<bool()> &isCanceled = {});

QString formatVerifyReport(const DeployPlan &plan, const VerifyResult &result);

// 在隔离数据目录创建完整的 3 大流程 / 4 子步骤可运行演示方案（含同名覆盖场景）。
bool createSampleDeployPlan(const QString &dataDir, DeployPlan *outPlan, QString *error = nullptr);

} // namespace dep
} // namespace tw
