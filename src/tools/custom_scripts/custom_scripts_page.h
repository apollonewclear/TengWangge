#pragma once

#include "core/platform_services.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QPointer>
#include <QProcess>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QWidget>

#include <memory>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QRadioButton;
class QSpinBox;
class QSplitter;
class QTableWidget;
class QTabWidget;
class QTemporaryFile;
class QTextDecoder;
class QTimer;

namespace QSourceHighlite {
class QSourceHighliter;
}

namespace tw {

class ElidedLabel;

struct CustomScriptItem
{
    QString id;
    QString name;
    QString category = QStringLiteral("自定义");
    QString description;
    QString interpreter = QStringLiteral("bash"); // bash / sh / python3 / direct
    bool useFile = false;                         // false = 内联脚本, true = 外部脚本文件
    QString scriptContent;
    QString scriptPath;
    QString workingDir;
    QString defaultArgs;
    QString envVars;
    int timeoutSec = 120;

    // 最近一次执行摘要（持久化以便下次打开直接看到结果）
    QString lastStatus;
    int lastExitCode = 0;
    qint64 lastElapsedMs = 0;
    QString lastRunAt;
};

struct ScriptRunRecord
{
    QString runTime;
    QString scriptId;
    QString scriptName;
    QString status; // 成功 / 失败 / 已取消 / 超时
    int exitCode = 0;
    qint64 elapsedMs = 0;
    QString fullLog;
    QString stdoutText;
    QString stderrText;
};

class CustomScriptsPage : public QWidget
{
    Q_OBJECT

public:
    CustomScriptsPage(const ToolServices &services, const QString &dataDir,
                      QWidget *dialogParent, QWidget *parent = nullptr);
    ~CustomScriptsPage() override;

    void abort();
    void persistPendingEdits();
    void loadSample();
    void revertSample();
    bool isSampleActive() const { return m_sampleActive; }
    bool isRunning() const { return m_running; }

    // 供单元测试与外部调用的公开方法
    int scriptCount() const { return m_items.size(); }
    int historyCount() const { return m_history.size(); }
    QString addScript(const CustomScriptItem &item, bool select = true);
    int importScriptsJsonFile(const QString &path, QString *error = nullptr);
    bool selectScriptById(const QString &id);
    bool runCurrentScript();
    void stopCurrentScript();
    QString currentOutputText() const;
    QString lastRunStatus() const { return m_lastRunStatus; }
    int lastExitCode() const { return m_lastExitCode; }
    QString aiContextSummary() const;
    void diagnoseWithAi();
    void refreshSyntaxTheme();

signals:
    void scriptStarted(const QString &scriptId);
    void scriptFinished(const QString &scriptId, bool success, int exitCode);

private:
    struct OutputChunk
    {
        QString channel; // "meta" / "stdout" / "stderr" / "result"
        QString text;
    };

    void buildUi();
    QString storageFilePath() const;
    QString historyFilePath() const;
    void loadFromDisk();
    bool saveToDisk(QString *error = nullptr) const;
    void loadHistoryFromDisk();
    void saveHistoryToDisk() const;
    void syncCategoryFilterOptions();
    void rebuildList();
    void loadEditorFromIndex(int index);
    bool commitEditorToCurrent();
    void updateControls();
    void updateSourceModeUi();
    void createNewScript();
    void duplicateCurrentScript();
    void deleteCurrentScript();
    void importScriptFile();
    void importScriptsJson();
    void exportScriptsJson();
    void browseScriptFile();
    void browseWorkingDir();
    void loadFileIntoInlineEditor();
    void compareOutputInSplit();
    void copyOutput();
    void exportOutput();
    void clearOutput();
    void appendChunk(const QString &channel, const QString &text);
    void renderFilteredOutput();
    void refreshHistoryTable();
    void showHistoryRecord(int row);
    void onProcessReadyStdout();
    void onProcessReadyStderr();
    void onProcessFinished(int exitCode, QProcess::ExitStatus exitStatus);
    void onProcessError(QProcess::ProcessError error);
    void onTimeout();
    void onElapsedTick();
    void finishExecution(const QString &status, int exitCode, const QString &summaryLine);
    int indexById(const QString &id) const;

    static QStringList splitCommandArgs(const QString &raw);

    ToolServices m_services;
    QString m_dataDir;
    QPointer<QWidget> m_dialogParent;

    QVector<CustomScriptItem> m_items;
    QVector<ScriptRunRecord> m_history;
    QVector<OutputChunk> m_chunks;
    int m_currentIndex = -1;
    bool m_loadingEditor = false;
    bool m_sampleActive = false;
    QVector<CustomScriptItem> m_preSampleItems;
    QString m_preSampleSelectedId;

    // 异步运行态
    bool m_running = false;
    bool m_userStopped = false;
    bool m_timedOut = false;
    bool m_outputTruncated = false;
    QString m_runningScriptId;
    QString m_runningScriptName;
    QString m_prevRunOutput;
    QString m_lastRunStatus;
    int m_lastExitCode = 0;
    QString m_curStdout;
    QString m_curStderr;
    QString m_curFullLog;
    NavigationLock m_lock;
    QPointer<QProcess> m_process;
    std::unique_ptr<QTemporaryFile> m_tempScript;
    std::unique_ptr<QTextDecoder> m_stdoutDecoder;
    std::unique_ptr<QTextDecoder> m_stderrDecoder;
    QElapsedTimer m_elapsed;
    QTimer *m_tickTimer = nullptr;
    QTimer *m_timeoutTimer = nullptr;

    // 左侧功能管理区
    QLineEdit *m_searchEdit = nullptr;
    QComboBox *m_catFilterCombo = nullptr;
    QListWidget *m_scriptList = nullptr;
    QPushButton *m_newBtn = nullptr;
    QPushButton *m_importBtn = nullptr;
    QPushButton *m_sampleBtn = nullptr;
    QPushButton *m_revertSampleBtn = nullptr;
    QPushButton *m_dupBtn = nullptr;
    QPushButton *m_delBtn = nullptr;
    QPushButton *m_importListBtn = nullptr;
    QPushButton *m_exportListBtn = nullptr;

    // 右侧动作栏与配置区
    ElidedLabel *m_titleLabel = nullptr;
    QLabel *m_catBadge = nullptr;
    QPushButton *m_runBtn = nullptr;
    QPushButton *m_stopBtn = nullptr;
    QPushButton *m_saveBtn = nullptr;
    QPushButton *m_compareBtn = nullptr;

    QTabWidget *m_topTabs = nullptr;
    QLineEdit *m_nameEdit = nullptr;
    QComboBox *m_categoryCombo = nullptr;
    QComboBox *m_interpCombo = nullptr;
    QSpinBox *m_timeoutSpin = nullptr;
    QLineEdit *m_descEdit = nullptr;
    QLineEdit *m_argsEdit = nullptr;
    QLineEdit *m_envVarsEdit = nullptr;
    QLineEdit *m_workDirEdit = nullptr;
    QPushButton *m_browseWorkDirBtn = nullptr;
    QRadioButton *m_inlineRadio = nullptr;
    QRadioButton *m_fileRadio = nullptr;
    QWidget *m_fileRow = nullptr;
    QLineEdit *m_scriptPathEdit = nullptr;
    QPushButton *m_browseScriptBtn = nullptr;
    QPushButton *m_loadFileBtn = nullptr;
    QPlainTextEdit *m_scriptEditor = nullptr;
    QSourceHighlite::QSourceHighliter *m_highlighter = nullptr;

    QTableWidget *m_historyTable = nullptr;

    // 底部执行过程与结果区
    QLabel *m_runStateLabel = nullptr;
    QLabel *m_exitCodeLabel = nullptr;
    QLabel *m_elapsedLabel = nullptr;
    QComboBox *m_outputFilterCombo = nullptr;
    QPushButton *m_aiDiagnoseBtn = nullptr;
    QPushButton *m_clearOutBtn = nullptr;
    QPushButton *m_copyOutBtn = nullptr;
    QPushButton *m_exportOutBtn = nullptr;
    QPlainTextEdit *m_outputView = nullptr;
};

} // namespace tw
