#pragma once

#include "core/platform_services.h"
#include "core/task_runner.h"
#include "tools/deploy/deploy_engine.h"

#include <QMutex>
#include <QVector>
#include <QWidget>

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;

namespace tw {

class FrozenColumnTableWidget;

// 部署结果校验页：
// 支持全量校验（自动处理跨步骤同名文件覆盖 Last-Writer-Wins 推演）与单步校验，
// 展示通过/不一致/缺失/已覆盖 KPI 汇总与逐文件 32 位 MD5 明细，支持导出校验报告。
class DeployVerifyPage : public QWidget
{
    Q_OBJECT

public:
    explicit DeployVerifyPage(const ToolServices &services, QWidget *parent = nullptr);

    void setPlans(const QVector<dep::DeployPlan> &plans, int currentPlanIdx);
    void selectPlanIndex(int index);

    void startFullVerify();
    void startSingleVerify();
    void verifyFullSyncForTest();
    void verifySingleSyncForTest(int stepIndex);
    void abort();

    const dep::VerifyResult &result() const { return m_result; }
    bool isRunning() const;

private:
    enum class FilterMode { All, AbnormalOnly, OverriddenOnly };

    void rebuildStepCombo();
    void setFilterMode(FilterMode mode);
    void rebuildTable();
    void updateSummaryBar();
    void updateRunningUi();
    void exportReport();

    ToolServices m_services;
    TaskRunner *m_runner = nullptr;
    mutable QMutex m_resultMutex;
    dep::VerifyResult m_pendingResult;
    dep::VerifyResult m_result;

    QVector<dep::DeployPlan> m_plans;
    int m_currentPlanIdx = -1;
    FilterMode m_filter = FilterMode::All;
    bool m_loadingUi = false;

    QComboBox *m_planCombo = nullptr;
    QComboBox *m_stepCombo = nullptr;
    QPushButton *m_fullVerifyBtn = nullptr;
    QPushButton *m_singleVerifyBtn = nullptr;
    QPushButton *m_filterAllBtn = nullptr;
    QPushButton *m_filterAbnormalBtn = nullptr;
    QPushButton *m_filterOverriddenBtn = nullptr;
    QLineEdit *m_searchEdit = nullptr;

    QLabel *m_statTotal = nullptr;
    QLabel *m_statPass = nullptr;
    QLabel *m_statMismatch = nullptr;
    QLabel *m_statMissing = nullptr;
    QLabel *m_statOverridden = nullptr;
    QLabel *m_statElapsed = nullptr;

    FrozenColumnTableWidget *m_table = nullptr;
};

} // namespace tw
