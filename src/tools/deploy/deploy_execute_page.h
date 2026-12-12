#pragma once

#include "core/platform_services.h"
#include "core/task_runner.h"
#include "tools/deploy/deploy_engine.h"

#include <QHash>
#include <QVector>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QTableWidget;

namespace tw {

class DeployFlowWidget;
class FrozenColumnTableWidget;

// 部署可视化执行页：
// 支持全量执行、按序单步推进、指定单步重跑、执行前预检、覆盖前自动备份与实时流程图/执行日志。
class DeployExecutePage : public QWidget
{
    Q_OBJECT

public:
    explicit DeployExecutePage(const ToolServices &services, QWidget *parent = nullptr);

    void setPlans(const QVector<dep::DeployPlan> &plans, int currentPlanIdx);
    void selectPlanIndex(int index);

    void runPreflight();
    void startFullExecution();
    void startNextStep();
    void startSelectedStep();
    void rollbackSelectedStep();
    void rollbackAllExecuted();
    void resetExecution();
    void refreshTheme();
    void abort();

    // 测试与自动化截图辅助（同步执行全量流程 / 同步回退）。
    void executeFullSyncForTest();
    bool rollbackStepSyncForTest(int flatIndex);
    bool rollbackAllSyncForTest();

    const QVector<dep::StepExecutionRecord> &records() const { return m_records; }
    DeployFlowWidget *flowWidget() const { return m_flowWidget; }
    bool isRunning() const;

signals:
    void executionFinished(bool allSuccess);

private:
    void startStepsExecution(const QVector<int> &stepIndices, const QString &taskTitle);
    void startRollbackSteps(const QVector<int> &stepIndices, const QString &taskTitle);
    void initPendingRecords();
    void refreshUiFromRecords();
    void updateRunningUi();
    void appendLogLine(const QString &line);
    void exportExecutionLog();
    int nextPendingStepIndex() const;
    int lastRollbackableStepIndex() const;

    ToolServices m_services;
    TaskRunner *m_runner = nullptr;
    QVector<dep::DeployPlan> m_plans;
    int m_currentPlanIdx = -1;
    QVector<dep::StepExecutionRecord> m_records;
    QHash<QString, QString> m_sessionUserPasswords;
    QHash<QString, QString> m_sessionDbPasswords; // 仅本会话内存缓存，绝不落盘
    QString m_lastBackupDir;
    bool m_loadingUi = false;

    QComboBox *m_planCombo = nullptr;
    QPushButton *m_preflightBtn = nullptr;
    QPushButton *m_runAllBtn = nullptr;
    QPushButton *m_runNextBtn = nullptr;
    QPushButton *m_runSelectedBtn = nullptr;
    QPushButton *m_rollbackStepBtn = nullptr;
    QPushButton *m_rollbackAllBtn = nullptr;
    QPushButton *m_stopBtn = nullptr;
    QPushButton *m_resetBtn = nullptr;
    QPushButton *m_densityBtn = nullptr;
    QCheckBox *m_stopOnErrorCheck = nullptr;
    QCheckBox *m_autoBackupCheck = nullptr;

    QLabel *m_statTotal = nullptr;
    QLabel *m_statSuccess = nullptr;
    QLabel *m_statFailed = nullptr;
    QLabel *m_statPending = nullptr;
    QLabel *m_statElapsed = nullptr;
    QLabel *m_backupLabel = nullptr;
    QProgressBar *m_progressBar = nullptr;

    DeployFlowWidget *m_flowWidget = nullptr;
    FrozenColumnTableWidget *m_recordTable = nullptr;
    QPlainTextEdit *m_logView = nullptr;
};

} // namespace tw
