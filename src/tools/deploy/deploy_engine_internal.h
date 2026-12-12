#pragma once

#include "tools/deploy/deploy_engine.h"

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>

namespace tw {
namespace dep {
namespace internal {

// ---- 内部结构体（供配置解析、预检与校验共享） ----

struct XmlPathSegment
{
    QString tag;
    int oneBasedIndex = 0;
    QString predAttr;
    QString predVal;
};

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

// ---- deploy_shell_fs.cpp：进程执行、提权、属性拷贝与归档辅助 ----

void copyPosixAttributes(const QString &srcPath, const QString &dstPath);
bool isZipArchive(const QString &path);
QString normalizeCleanPath(const QString &path);
bool runProcessWithCancel(const QString &program, const QStringList &args,
                          const std::function<bool()> &isCanceled,
                          QByteArray *stdOut, QByteArray *stdErr,
                          bool *wasCanceled, QString *error);
QString shellQuote(const QString &raw);
QString redactSecret(QString text, const QString &secret);
bool isSafeShellIdentifier(const QString &name);
bool runShellAsUser(const QString &user, const QString &password, const QString &shellCmd,
                    const std::function<bool()> &isCanceled,
                    QByteArray *stdOut, QByteArray *stdErr,
                    bool *wasCanceled, QString *error);
bool backupExistingTarget(const QString &targetPath, const QString &backupRoot,
                          QString *outBackupPath, QString *error);
bool copySingleFilePreservingMeta(const QString &srcPath, const QString &dstPath,
                                  bool overwrite, const QString &backupRoot,
                                  QVector<FileRollbackEntry> *rollbackEntries,
                                  QString *error);
bool readFileBytesMaybePrivileged(const QString &filePath,
                                  const QString &runAsUser,
                                  const QString &runAsPassword,
                                  QByteArray *outBytes,
                                  QString *outError);
bool readFileTextMaybePrivileged(const QString &filePath,
                                 const QString &runAsUser,
                                 const QString &runAsPassword,
                                 QString *outText,
                                 QString *outError,
                                 const QString &encoding = QString(),
                                 QByteArray *outRawBytes = nullptr,
                                 QString *outDetectedEncoding = nullptr);

// ---- deploy_sql_ops.cpp：单脚本数据库执行引擎 ----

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
                           QString *outError);

// ---- deploy_config_ops.cpp：多格式配置解析与批量模板辅助 ----

bool parseIniSectionHeader(const QString &trimmedLine, QString *outSec);
bool parseKeyValueLine(const QString &line, QString *outKey, QString *outVal,
                       QString *outPrefix, QString *outSuffixComment);
bool readIniOrKvValue(const QString &text, ConfigFileFormat fmt, const QString &targetSec,
                      const QString &targetKey, QString *outVal);
QString formatCommentLine(const QString &raw);
bool readHostsIpForHostname(const QString &text, const QString &targetHost, QString *outIp);
bool parseXmlPathSegments(const QString &rawPath, QVector<XmlPathSegment> *outSegs, QString *outError);
QString normalizeXmlAttrName(const QString &rawKey);
bool readXmlNodeValue(const QString &xmlText, const QString &path, const QString &rawAttr,
                      QString *outVal, bool *outFound);
BatchTemplateOptions parseBatchTemplateOptions(const QString &sectionOptions);
QVector<QStringList> parseBatchTemplateItems(const QString &itemsSpec);
QString expandBatchTemplateItemText(const QString &tpl, int seqIndex, const QStringList &cols);

} // namespace internal
} // namespace dep
} // namespace tw
