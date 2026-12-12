#include "tools/deploy/deploy_execute_page.h"

#include "shell/frozen_views.h"
#include "shell/page_chrome.h"
#include "shell/theme.h"
#include "tools/deploy/deploy_flow_widget.h"

#include <QBrush>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QMessageBox>
#include <QMetaObject>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollArea>
#include <QSplitter>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QVBoxLayout>

namespace tw {
namespace {

QTableWidgetItem *makeCell(const QString &text, Qt::Alignment align = Qt::AlignLeft | Qt::AlignVCenter)
{
    auto *it = new QTableWidgetItem(text);
    it->setTextAlignment(static_cast<int>(align));
    return it;
}

QColor stateColor(dep::StepRunState st, const Theme &theme)
{
    switch (st) {
    case dep::StepRunState::Success: return theme.statusSuccess;
    case dep::StepRunState::Failed: return theme.danger;
    case dep::StepRunState::Running: return theme.primary;
    case dep::StepRunState::Canceled: return theme.accent;
    case dep::StepRunState::RolledBack:
        return Theme::activeMode() == ThemeMode::Dark ? QColor(0xa7, 0x8b, 0xfa) : QColor(0x7c, 0x3a, 0xed);
    case dep::StepRunState::Pending:
    case dep::StepRunState::Skipped:
        return theme.textMuted;
    }
    return theme.textMuted;
}

} // namespace

DeployExecutePage::DeployExecutePage(const ToolServices &services, QWidget *parent)
    : QWidget(parent)
    , m_services(services)
    , m_runner(new TaskRunner(services, this))
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(8, 6, 8, 4);
    root->setSpacing(5);

    // ---- 顶部控制栏 ----
    auto *ctrlRow = new QHBoxLayout;
    ctrlRow->setContentsMargins(0, 0, 0, 0);
    ctrlRow->setSpacing(6);

    m_planCombo = new QComboBox;
    m_planCombo->setMinimumWidth(180);
    m_preflightBtn = ui::makeActionButton(QStringLiteral("预检"), QStringLiteral("info"));
    m_preflightBtn->setToolTip(QStringLiteral("执行前预检路径与压缩包有效性"));
    m_runAllBtn = ui::makeActionButton(QStringLiteral("全量执行"), QStringLiteral("play"));
    m_runNextBtn = ui::makeActionButton(QStringLiteral("单步推进"), QStringLiteral("copy_right"));
    m_runSelectedBtn = ui::makeActionButton(QStringLiteral("执行选中"), QStringLiteral("refresh"));
    m_rollbackStepBtn = ui::makeActionButton(QStringLiteral("单步回退"), QStringLiteral("copy_left"));
    m_rollbackStepBtn->setToolTip(QStringLiteral("回退选中步骤（未选中时回退最近一步），恢复被覆盖的原文件并删除新增文件"));
    m_rollbackAllBtn = ui::makeActionButton(QStringLiteral("全部回退"), QStringLiteral("copy_left"));
    m_rollbackAllBtn->setToolTip(QStringLiteral("按逆序（LIFO）回退全部已执行步骤，精准还原覆盖前状态"));
    m_stopBtn = ui::makeActionButton(QStringLiteral("停止"), QStringLiteral("delete"));
    m_stopBtn->setEnabled(false);
    m_resetBtn = new QPushButton(QStringLiteral("重置"));

    m_stopOnErrorCheck = new QCheckBox(QStringLiteral("遇错中止"));
    m_stopOnErrorCheck->setChecked(true);
    m_stopOnErrorCheck->setToolTip(QStringLiteral("配合单步骤“遇错终止/遇错跳过”策略生效"));
    m_autoBackupCheck = new QCheckBox(QStringLiteral("覆盖前备份"));
    m_autoBackupCheck->setChecked(true);
    m_autoBackupCheck->setToolTip(QStringLiteral("开启后覆写前自动按步骤备份原文件，确保回退可精准还原"));

    ctrlRow->addWidget(ui::makeLabel(QStringLiteral("部署方案:"), "fieldLabel"));
    ctrlRow->addWidget(m_planCombo);
    ctrlRow->addWidget(m_preflightBtn);
    ctrlRow->addWidget(m_runAllBtn);
    ctrlRow->addWidget(m_runNextBtn);
    ctrlRow->addWidget(m_runSelectedBtn);
    ctrlRow->addWidget(m_rollbackStepBtn);
    ctrlRow->addWidget(m_rollbackAllBtn);
    ctrlRow->addWidget(m_stopBtn);
    ctrlRow->addWidget(m_resetBtn);
    ctrlRow->addStretch(1);
    ctrlRow->addWidget(m_stopOnErrorCheck);
    ctrlRow->addWidget(m_autoBackupCheck);
    root->addLayout(ctrlRow);

    // ---- 汇总状态条 ----
    auto *summaryBar = new QFrame;
    summaryBar->setObjectName(QStringLiteral("summaryBar"));
    auto *sumLayout = new QHBoxLayout(summaryBar);
    sumLayout->setContentsMargins(8, 4, 8, 4);
    sumLayout->setSpacing(6);

    auto makeBadge = [](const QString &text, const char *role) {
        QLabel *lbl = ui::makeLabel(text, role);
        lbl->setWordWrap(false);
        return lbl;
    };
    m_statTotal = makeBadge(QStringLiteral("总步骤: 0"), "statTotal");
    m_statSuccess = makeBadge(QStringLiteral("成功: 0"), "statSame");
    m_statFailed = makeBadge(QStringLiteral("失败: 0"), "statDiff");
    m_statPending = makeBadge(QStringLiteral("待执行: 0"), "statLeft");
    m_statElapsed = makeBadge(QStringLiteral("总耗时: 0 ms"), "hint");
    m_backupLabel = makeBadge(QStringLiteral("备份目录：尚未产生备份"), "hint");

    m_progressBar = new QProgressBar;
    m_progressBar->setRange(0, 100);
    m_progressBar->setFixedWidth(100);
    m_progressBar->setFixedHeight(8);
    m_progressBar->setTextVisible(false);
    m_progressBar->hide();

    sumLayout->addWidget(m_statTotal);
    sumLayout->addWidget(m_statSuccess);
    sumLayout->addWidget(m_statFailed);
    sumLayout->addWidget(m_statPending);
    sumLayout->addWidget(m_statElapsed);
    sumLayout->addWidget(m_progressBar);
    sumLayout->addStretch(1);
    sumLayout->addWidget(m_backupLabel);
    root->addWidget(summaryBar);

    // ---- 上下可拖拽分栏：上方高密度可折叠流程图 + 下方明细表/日志 ----
    QSplitter *mainSplit = ui::makeSplitter(Qt::Vertical, this);

    auto *flowPane = new QWidget;
    auto *flowPaneLayout = new QVBoxLayout(flowPane);
    flowPaneLayout->setContentsMargins(0, 0, 0, 2);
    flowPaneLayout->setSpacing(3);

    auto *flowHead = new QHBoxLayout;
    flowHead->setContentsMargins(0, 0, 0, 0);
    flowHead->setSpacing(6);
    QLabel *flowTitle = ui::makeLabel(QStringLiteral("可视化流程图（点击大流程标题可折叠/展开，悬停节点查看详情）"), "paneTitle");
    flowTitle->setWordWrap(false);
    m_densityBtn = new QPushButton(QStringLiteral("视图：紧凑"));
    m_densityBtn->setToolTip(QStringLiteral("在紧凑高密度视图（适配几十上百流程）与详细视图间切换"));
    QPushButton *collapseAllBtn = new QPushButton(QStringLiteral("全部折叠"));
    QPushButton *expandAllBtn = new QPushButton(QStringLiteral("全部展开"));
    flowHead->addWidget(flowTitle);
    flowHead->addStretch(1);
    flowHead->addWidget(m_densityBtn);
    flowHead->addWidget(collapseAllBtn);
    flowHead->addWidget(expandAllBtn);
    flowPaneLayout->addLayout(flowHead);

    auto *flowArea = new QScrollArea;
    flowArea->setWidgetResizable(true);
    flowArea->setFrameShape(QFrame::StyledPanel);
    flowArea->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    flowArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    flowArea->setMinimumHeight(110);
    m_flowWidget = new DeployFlowWidget;
    flowArea->setWidget(m_flowWidget);
    flowPaneLayout->addWidget(flowArea, 1);
    mainSplit->addWidget(flowPane);

    // ---- 下部分栏：左侧步骤明细表 + 右侧实时执行日志 ----
    QSplitter *bottomSplit = ui::makeSplitter(Qt::Horizontal, this);

    auto *tableBox = new QWidget;
    auto *tableLayout = new QVBoxLayout(tableBox);
    tableLayout->setContentsMargins(0, 0, 4, 0);
    tableLayout->setSpacing(3);
    tableLayout->addWidget(ui::makeLabel(QStringLiteral("步骤执行明细（起止时间 / 状态 / 耗时）"), "paneTitle"));

    m_recordTable = new FrozenColumnTableWidget(2);
    m_recordTable->setAccessibleName(QStringLiteral("部署执行步骤明细表"));
    ui::configureDataTable(m_recordTable,
                           {QStringLiteral("#"),
                            QStringLiteral("流程名称"),
                            QStringLiteral("类型"),
                            QStringLiteral("状态"),
                            QStringLiteral("开始时间"),
                            QStringLiteral("结束时间"),
                            QStringLiteral("耗时"),
                            QStringLiteral("文件数"),
                            QStringLiteral("执行摘要")});
    m_recordTable->setColumnWidth(0, 46);
    m_recordTable->setColumnWidth(1, 150);
    m_recordTable->setColumnWidth(2, 72);
    m_recordTable->setColumnWidth(3, 64);
    m_recordTable->setColumnWidth(4, 76);
    m_recordTable->setColumnWidth(5, 76);
    m_recordTable->setColumnWidth(6, 62);
    m_recordTable->setColumnWidth(7, 56);
    m_recordTable->setColumnWidth(8, 220);
    m_recordTable->syncFrozenColumns();
    tableLayout->addWidget(m_recordTable, 1);

    auto *logBox = new QWidget;
    auto *logLayout = new QVBoxLayout(logBox);
    logLayout->setContentsMargins(4, 0, 0, 0);
    logLayout->setSpacing(3);
    auto *logHead = new QHBoxLayout;
    logHead->setContentsMargins(0, 0, 0, 0);
    logHead->addWidget(ui::makeLabel(QStringLiteral("执行日志"), "paneTitle"));
    logHead->addStretch(1);
    QPushButton *exportLogBtn = ui::makeActionButton(QStringLiteral("导出日志"), QStringLiteral("export"));
    logHead->addWidget(exportLogBtn);
    logLayout->addLayout(logHead);

    m_logView = new QPlainTextEdit;
    m_logView->setReadOnly(true);
    m_logView->setAccessibleName(QStringLiteral("部署执行日志"));
    QFont mono = m_logView->font();
    mono.setFamily(QStringLiteral("DejaVu Sans Mono"));
    mono.setStyleHint(QFont::Monospace);
    mono.setPixelSize(11);
    m_logView->setFont(mono);
    logLayout->addWidget(m_logView, 1);

    bottomSplit->addWidget(tableBox);
    bottomSplit->addWidget(logBox);
    bottomSplit->setStretchFactor(0, 3);
    bottomSplit->setStretchFactor(1, 2);
    bottomSplit->setSizes({700, 440});
    mainSplit->addWidget(bottomSplit);
    mainSplit->setStretchFactor(0, 2);
    mainSplit->setStretchFactor(1, 3);
    mainSplit->setSizes({215, 360});
    root->addWidget(mainSplit, 1);

    // ---- 信号连接 ----
    connect(m_planCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (!m_loadingUi)
            selectPlanIndex(idx);
    });
    connect(m_preflightBtn, &QPushButton::clicked, this, &DeployExecutePage::runPreflight);
    connect(m_runAllBtn, &QPushButton::clicked, this, &DeployExecutePage::startFullExecution);
    connect(m_runNextBtn, &QPushButton::clicked, this, &DeployExecutePage::startNextStep);
    connect(m_runSelectedBtn, &QPushButton::clicked, this, &DeployExecutePage::startSelectedStep);
    connect(m_rollbackStepBtn, &QPushButton::clicked, this, &DeployExecutePage::rollbackSelectedStep);
    connect(m_rollbackAllBtn, &QPushButton::clicked, this, &DeployExecutePage::rollbackAllExecuted);
    connect(m_stopBtn, &QPushButton::clicked, this, [this]() { m_runner->cancelAndWait(); });
    connect(m_resetBtn, &QPushButton::clicked, this, &DeployExecutePage::resetExecution);
    connect(m_densityBtn, &QPushButton::clicked, this, [this]() {
        const bool nextCompact = !m_flowWidget->isCompactMode();
        m_flowWidget->setCompactMode(nextCompact);
        m_densityBtn->setText(nextCompact ? QStringLiteral("视图：紧凑") : QStringLiteral("视图：详细"));
    });
    connect(collapseAllBtn, &QPushButton::clicked, m_flowWidget, &DeployFlowWidget::collapseAllGroups);
    connect(expandAllBtn, &QPushButton::clicked, m_flowWidget, &DeployFlowWidget::expandAllGroups);
    connect(exportLogBtn, &QPushButton::clicked, this, &DeployExecutePage::exportExecutionLog);

    connect(m_flowWidget, &DeployFlowWidget::stepClicked, this, [this](int idx) {
        if (idx >= 0 && idx < m_recordTable->rowCount())
            m_recordTable->selectRow(idx);
    });
    connect(m_recordTable, &QTableWidget::currentCellChanged, this, [this](int row, int, int, int) {
        if (row >= 0)
            m_flowWidget->setSelectedStep(row);
    });

    connect(m_runner, &TaskRunner::progressChanged, this, [this](int pct) {
        m_progressBar->setValue(pct);
    });
    connect(m_runner, &TaskRunner::finished, this, [this](bool success, bool canceled, const QString &) {
        updateRunningUi();
        refreshUiFromRecords();
        emit executionFinished(success && !canceled);
    });
}

void DeployExecutePage::setPlans(const QVector<dep::DeployPlan> &plans, int currentPlanIdx)
{
    m_plans = plans;
    m_loadingUi = true;
    m_planCombo->clear();
    for (const dep::DeployPlan &p : m_plans)
        m_planCombo->addItem(QStringLiteral("%1 (%2步)").arg(p.name).arg(dep::countPlanLeafSteps(p)));
    const int targetIdx = (currentPlanIdx >= 0 && currentPlanIdx < m_plans.size())
        ? currentPlanIdx
        : (m_plans.isEmpty() ? -1 : 0);
    if (targetIdx >= 0)
        m_planCombo->setCurrentIndex(targetIdx);
    m_loadingUi = false;
    selectPlanIndex(targetIdx);
}

void DeployExecutePage::selectPlanIndex(int index)
{
    if (index < 0 || index >= m_plans.size()) {
        m_currentPlanIdx = -1;
        m_records.clear();
        refreshUiFromRecords();
        return;
    }
    m_currentPlanIdx = index;
    const dep::DeployPlan &p = m_plans.at(index);
    m_stopOnErrorCheck->setChecked(p.stopOnError);
    m_autoBackupCheck->setChecked(p.autoBackup);
    initPendingRecords();
    m_logView->clear();
    m_lastBackupDir.clear();
    refreshUiFromRecords();
}

bool DeployExecutePage::isRunning() const
{
    return m_runner->isRunning();
}

void DeployExecutePage::abort()
{
    m_runner->abort();
    updateRunningUi();
}

void DeployExecutePage::initPendingRecords()
{
    m_records.clear();
    if (m_currentPlanIdx < 0 || m_currentPlanIdx >= m_plans.size())
        return;
    const QVector<dep::FlattenedStep> flat = dep::flattenPlanSteps(m_plans.at(m_currentPlanIdx));
    for (const dep::FlattenedStep &fs : flat) {
        dep::StepExecutionRecord r;
        r.stepIndex = fs.flatIndex;
        r.hierarchyNo = fs.hierarchyNo;
        r.groupPath = fs.groupPath;
        r.topGroupName = fs.topGroupName;
        r.stepId = fs.step.id;
        r.stepName = fs.step.name;
        r.type = fs.step.type;
        r.state = fs.effectiveEnabled ? dep::StepRunState::Pending : dep::StepRunState::Skipped;
        r.summary = fs.effectiveEnabled ? QStringLiteral("等待执行") : QStringLiteral("已禁用");
        m_records.append(r);
    }
}

void DeployExecutePage::runPreflight()
{
    if (m_currentPlanIdx < 0 || m_currentPlanIdx >= m_plans.size())
        return;
    const dep::DeployPlan &p = m_plans.at(m_currentPlanIdx);
    const QStringList issues = dep::preflightCheck(p);
    appendLogLine(QStringLiteral("==== 执行前预检：%1 ====").arg(p.name));
    if (issues.isEmpty()) {
        const QString okMsg = QStringLiteral("预检通过：全部 %1 个子步骤路径与压缩包均有效。")
                                  .arg(dep::countPlanLeafSteps(p));
        appendLogLine(okMsg);
        m_services.logSuccess(okMsg);
        m_services.showStatus(StatusState::Success, okMsg);
    } else {
        for (const QString &iss : issues)
            appendLogLine(QStringLiteral("[预检告警] %1").arg(iss));
        const QString errMsg = QStringLiteral("预检发现 %1 项问题，请先检查执行日志并修正配置").arg(issues.size());
        m_services.logWarning(errMsg);
        m_services.showStatus(StatusState::Error, errMsg);
    }
}

void DeployExecutePage::resetExecution()
{
    if (m_runner->isRunning())
        return;
    initPendingRecords();
    m_logView->clear();
    m_lastBackupDir.clear();
    refreshUiFromRecords();
    m_services.showStatus(StatusState::Info, QStringLiteral("已重置流程执行状态"));
}

int DeployExecutePage::nextPendingStepIndex() const
{
    for (int i = 0; i < m_records.size(); ++i) {
        if (m_records.at(i).state == dep::StepRunState::Pending
            || m_records.at(i).state == dep::StepRunState::Failed
            || m_records.at(i).state == dep::StepRunState::RolledBack) {
            return i;
        }
    }
    return -1;
}

int DeployExecutePage::lastRollbackableStepIndex() const
{
    for (int i = m_records.size() - 1; i >= 0; --i) {
        if (m_records.at(i).canRollback())
            return i;
    }
    return -1;
}

void DeployExecutePage::rollbackSelectedStep()
{
    if (m_runner->isRunning() || m_records.isEmpty())
        return;
    int idx = m_flowWidget->selectedStep();
    if (idx < 0)
        idx = m_recordTable->currentRow();
    if (idx < 0 || idx >= m_records.size() || !m_records.at(idx).canRollback())
        idx = lastRollbackableStepIndex();
    if (idx < 0) {
        m_services.showStatus(StatusState::Info, QStringLiteral("当前没有可回退的已执行步骤"));
        return;
    }
    const auto reply = QMessageBox::question(
        this,
        QStringLiteral("确认单步回退"),
        QStringLiteral("确定要回退步骤 #%1（%2）吗？\n将恢复被覆盖的原文件，并删除该步骤新增的文件。")
            .arg(m_records.at(idx).hierarchyNo, m_records.at(idx).stepName),
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::Yes);
    if (reply != QMessageBox::Yes)
        return;

    startRollbackSteps({idx}, QStringLiteral("单步回退 #%1").arg(m_records.at(idx).hierarchyNo));
}

void DeployExecutePage::rollbackAllExecuted()
{
    if (m_runner->isRunning() || m_records.isEmpty())
        return;
    QVector<int> indices;
    for (int i = m_records.size() - 1; i >= 0; --i) {
        if (m_records.at(i).canRollback())
            indices.append(i);
    }
    if (indices.isEmpty()) {
        m_services.showStatus(StatusState::Info, QStringLiteral("当前没有可回退的已执行步骤"));
        return;
    }
    const auto reply = QMessageBox::question(
        this,
        QStringLiteral("确认全部回退"),
        QStringLiteral("确定要按逆序回退全部 %1 个已执行步骤吗？\n将逐层恢复被覆盖的原文件，并清理本次部署新增的文件。")
            .arg(indices.size()),
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::No);
    if (reply != QMessageBox::Yes)
        return;

    startRollbackSteps(indices, QStringLiteral("全部逆序回退（共 %1 步）").arg(indices.size()));
}

void DeployExecutePage::startRollbackSteps(const QVector<int> &stepIndices, const QString &taskTitle)
{
    QVector<dep::StepExecutionRecord> snapshot = m_records;
    m_progressBar->setValue(0);
    m_progressBar->show();

    m_runner->start(
        taskTitle,
        [this, snapshot, stepIndices](TaskControl &ctl, QString *errOut) mutable -> bool {
            bool allOk = true;
            const int total = stepIndices.size();
            for (int k = 0; k < total; ++k) {
                if (ctl.isCancelRequested()) {
                    allOk = false;
                    break;
                }
                const int idx = stepIndices.at(k);
                if (idx < 0 || idx >= snapshot.size())
                    continue;
                QString err;
                const bool ok = dep::rollbackStep(
                    &snapshot[idx],
                    [this](const QString &line) {
                        QMetaObject::invokeMethod(this, [this, line]() {
                            appendLogLine(line);
                        }, Qt::QueuedConnection);
                    },
                    &err);
                const dep::StepExecutionRecord updated = snapshot.at(idx);
                QMetaObject::invokeMethod(this, [this, idx, updated]() {
                    if (idx >= 0 && idx < m_records.size()) {
                        m_records[idx] = updated;
                        m_flowWidget->setSelectedStep(idx);
                        refreshUiFromRecords();
                    }
                }, Qt::QueuedConnection);
                ctl.reportProgress((k + 1) * 100 / qMax(1, total),
                                   QStringLiteral("回退 #%1").arg(updated.hierarchyNo));
                if (!ok) {
                    allOk = false;
                    if (errOut)
                        *errOut = err;
                }
            }
            return allOk;
        });
    updateRunningUi();
}

void DeployExecutePage::startFullExecution()
{
    if (m_runner->isRunning() || m_currentPlanIdx < 0 || m_currentPlanIdx >= m_plans.size())
        return;
    initPendingRecords();
    m_logView->clear();
    QVector<int> indices;
    for (int i = 0; i < m_records.size(); ++i)
        indices.append(i);
    if (indices.isEmpty()) {
        m_services.showStatus(StatusState::Error, QStringLiteral("当前方案没有可执行的子步骤"));
        return;
    }
    startStepsExecution(indices, QStringLiteral("全量部署执行中"));
}

void DeployExecutePage::startNextStep()
{
    if (m_runner->isRunning() || m_currentPlanIdx < 0 || m_currentPlanIdx >= m_plans.size())
        return;
    const int nextIdx = nextPendingStepIndex();
    if (nextIdx < 0) {
        m_services.showStatus(StatusState::Info, QStringLiteral("全部步骤均已执行完毕，可点击“重置”重新开始"));
        return;
    }
    startStepsExecution({nextIdx}, QStringLiteral("单步执行 #%1").arg(m_records.at(nextIdx).hierarchyNo));
}

void DeployExecutePage::startSelectedStep()
{
    if (m_runner->isRunning() || m_currentPlanIdx < 0 || m_currentPlanIdx >= m_plans.size())
        return;
    int idx = m_flowWidget->selectedStep();
    if (idx < 0)
        idx = m_recordTable->currentRow();
    if (idx < 0 || idx >= m_records.size()) {
        m_services.showStatus(StatusState::Error, QStringLiteral("请先在流程图或明细表中选中要执行的步骤"));
        return;
    }
    startStepsExecution({idx}, QStringLiteral("执行选中步骤 #%1").arg(m_records.at(idx).hierarchyNo));
}

void DeployExecutePage::startStepsExecution(const QVector<int> &stepIndices, const QString &taskTitle)
{
    dep::DeployPlan plan = m_plans.at(m_currentPlanIdx);
    QVector<dep::FlattenedStep> flat = dep::flattenPlanSteps(plan);

    // 校验数据库步骤对应的数据源密码（达梦/金仓/Shell 等需要认证的数据源，密码仅会话内存缓存绝不落盘）
    for (int idx : stepIndices) {
        if (idx < 0 || idx >= flat.size())
            continue;
        const dep::FlattenedStep &fs = flat.at(idx);
        if (!fs.effectiveEnabled || fs.step.type != dep::StepType::ExecuteSql)
            continue;
        for (dep::DbConnectionProfile &dp : plan.dbProfiles) {
            if (dp.id != fs.step.dbProfileId)
                continue;
            const bool needsPwd = (dp.engine == dep::DbEngineType::DamengDisql
                                   || dp.engine == dep::DbEngineType::KingbaseKsql);
            if (!needsPwd)
                break;
            if (!dp.password.isEmpty()) {
                m_sessionDbPasswords.insert(dp.id, dp.password);
            } else if (m_sessionDbPasswords.contains(dp.id)) {
                dp.password = m_sessionDbPasswords.value(dp.id);
            } else {
                bool ok = false;
                const QString pwd = QInputDialog::getText(
                    this,
                    QStringLiteral("输入数据库密码"),
                    QStringLiteral("步骤 #%1 (%2) 使用数据源 “%3” (%4@%5:%6)。\n请输入数据库密码（防窥显示，仅本会话内存保存）：")
                        .arg(fs.hierarchyNo, fs.step.name, dp.name, dp.username, dp.host)
                        .arg(dp.port),
                    QLineEdit::Password,
                    QString(),
                    &ok);
                if (!ok) {
                    m_services.showStatus(StatusState::Info, QStringLiteral("已取消执行：未提供数据源 %1 的密码").arg(dp.name));
                    return;
                }
                m_sessionDbPasswords.insert(dp.id, pwd);
                dp.password = pwd;
            }
            break;
        }
    }

    // 校验指定非当前用户的步骤密码：优先取配置页内存密码或会话缓存，缺失时弹窗防窥输入（绝不落盘）
    for (int idx : stepIndices) {
        if (idx < 0 || idx >= flat.size())
            continue;
        dep::FlattenedStep &fs = flat[idx];
        if (!fs.effectiveEnabled)
            continue;
        const QString u = fs.step.runAsUser.trimmed();
        if (dep::isCurrentSystemUser(u))
            continue;
        if (!fs.step.runAsPassword.isEmpty()) {
            m_sessionUserPasswords.insert(u, fs.step.runAsPassword);
        } else if (m_sessionUserPasswords.contains(u)) {
            fs.step.runAsPassword = m_sessionUserPasswords.value(u);
        } else {
            bool ok = false;
            const QString pwd = QInputDialog::getText(
                this,
                QStringLiteral("输入执行用户密码"),
                QStringLiteral("步骤 #%1 (%2) 指定以用户 “%3” 执行。\n请输入密码（防窥显示，仅本会话内存保存）：")
                    .arg(fs.hierarchyNo, fs.step.name, u),
                QLineEdit::Password,
                QString(),
                &ok);
            if (!ok || pwd.isEmpty()) {
                m_services.showStatus(StatusState::Info, QStringLiteral("已取消执行：未提供用户 %1 的密码").arg(u));
                return;
            }
            m_sessionUserPasswords.insert(u, pwd);
            fs.step.runAsPassword = pwd;
        }
    }

    const bool stopOnError = m_stopOnErrorCheck->isChecked();
    const bool autoBackup = m_autoBackupCheck->isChecked();
    QString backupRoot;
    if (autoBackup && !m_services.dataDir().isEmpty()) {
        const QString runId = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss"));
        backupRoot = QDir(m_services.dataDir()).filePath(QStringLiteral("deploy/backups/%1").arg(runId));
        m_lastBackupDir = backupRoot;
    }

    m_progressBar->setValue(0);
    m_progressBar->show();

    m_runner->start(
        taskTitle,
        [this, plan, flat, stepIndices, stopOnError, backupRoot](TaskControl &ctl, QString *errOut) -> bool {
            bool allOk = true;
            const int total = stepIndices.size();
            for (int k = 0; k < total; ++k) {
                if (ctl.isCancelRequested()) {
                    allOk = false;
                    break;
                }
                const int idx = stepIndices.at(k);
                if (idx < 0 || idx >= flat.size())
                    continue;
                const dep::FlattenedStep &fs = flat.at(idx);
                const QString lastExtract = dep::findExtractDirBeforeStep(plan, idx);

                QMetaObject::invokeMethod(this, [this, idx]() {
                    if (idx >= 0 && idx < m_records.size()) {
                        m_records[idx].state = dep::StepRunState::Running;
                        m_records[idx].startTime = QDateTime::currentDateTime();
                        m_records[idx].endTime = QDateTime();
                        m_flowWidget->setSelectedStep(idx);
                        refreshUiFromRecords();
                    }
                }, Qt::QueuedConnection);

                dep::StepExecutionRecord rec = dep::executeStep(
                    fs.step, idx, lastExtract, backupRoot,
                    [&ctl]() { return ctl.isCancelRequested(); },
                    [this](const QString &line) {
                        QMetaObject::invokeMethod(this, [this, line]() {
                            appendLogLine(line);
                        }, Qt::QueuedConnection);
                    },
                    fs.hierarchyNo, fs.groupPath, fs.topGroupName, fs.effectiveEnabled, plan.variables, plan.dbProfiles);

                QMetaObject::invokeMethod(this, [this, idx, rec]() {
                    if (idx >= 0 && idx < m_records.size()) {
                        m_records[idx] = rec;
                        refreshUiFromRecords();
                    }
                }, Qt::QueuedConnection);

                ctl.reportProgress((k + 1) * 100 / qMax(1, total),
                                   QStringLiteral("步骤 #%1 %2").arg(fs.hierarchyNo, dep::stepRunStateName(rec.state)));

                if (rec.state == dep::StepRunState::Failed || rec.state == dep::StepRunState::Canceled) {
                    allOk = false;
                    if (errOut)
                        *errOut = rec.errorMessage.isEmpty() ? rec.summary : rec.errorMessage;
                    if (rec.state == dep::StepRunState::Canceled)
                        break;
                    const bool shouldStop = (fs.step.errorPolicy == dep::StepErrorPolicy::StopOnError) && stopOnError;
                    if (shouldStop) {
                        QMetaObject::invokeMethod(this, [this, no = fs.hierarchyNo]() {
                            appendLogLine(QStringLiteral("[策略] 步骤 #%1 失败，按“遇错终止”策略停止后续流程").arg(no));
                        }, Qt::QueuedConnection);
                        break;
                    }
                    QMetaObject::invokeMethod(this, [this, no = fs.hierarchyNo]() {
                        appendLogLine(QStringLiteral("[策略] 步骤 #%1 失败，按“遇错跳过”策略继续执行后续流程").arg(no));
                    }, Qt::QueuedConnection);
                }
            }
            return allOk;
        });

    updateRunningUi();
}

void DeployExecutePage::executeFullSyncForTest()
{
    if (m_currentPlanIdx < 0 || m_currentPlanIdx >= m_plans.size())
        return;
    const dep::DeployPlan &plan = m_plans.at(m_currentPlanIdx);
    const QVector<dep::FlattenedStep> flat = dep::flattenPlanSteps(plan);
    initPendingRecords();
    m_logView->clear();
    QString backupRoot;
    if (m_autoBackupCheck->isChecked() && !m_services.dataDir().isEmpty()) {
        backupRoot = QDir(m_services.dataDir()).filePath(QStringLiteral("deploy/backups/test_run"));
        m_lastBackupDir = backupRoot;
    }

    for (int i = 0; i < flat.size(); ++i) {
        const dep::FlattenedStep &fs = flat.at(i);
        const QString lastExtract = dep::findExtractDirBeforeStep(plan, i);
        dep::StepExecutionRecord rec = dep::executeStep(
            fs.step, i, lastExtract, backupRoot, {},
            [this](const QString &line) { appendLogLine(line); },
            fs.hierarchyNo, fs.groupPath, fs.topGroupName, fs.effectiveEnabled, plan.variables, plan.dbProfiles);
        m_records[i] = rec;
        if (rec.state == dep::StepRunState::Failed) {
            const bool shouldStop = (fs.step.errorPolicy == dep::StepErrorPolicy::StopOnError)
                && m_stopOnErrorCheck->isChecked();
            if (shouldStop)
                break;
        }
    }
    m_flowWidget->setSelectedStep(flat.isEmpty() ? -1 : flat.size() - 1);
    refreshUiFromRecords();
}

bool DeployExecutePage::rollbackStepSyncForTest(int flatIndex)
{
    if (flatIndex < 0 || flatIndex >= m_records.size())
        return false;
    const bool ok = dep::rollbackStep(&m_records[flatIndex], [this](const QString &line) { appendLogLine(line); });
    refreshUiFromRecords();
    return ok;
}

bool DeployExecutePage::rollbackAllSyncForTest()
{
    bool allOk = true;
    for (int i = m_records.size() - 1; i >= 0; --i) {
        if (m_records.at(i).canRollback()) {
            if (!dep::rollbackStep(&m_records[i], [this](const QString &line) { appendLogLine(line); }))
                allOk = false;
        }
    }
    refreshUiFromRecords();
    return allOk;
}

void DeployExecutePage::updateRunningUi()
{
    const bool running = m_runner->isRunning();
    const bool hasRollbackable = (lastRollbackableStepIndex() >= 0);
    m_planCombo->setEnabled(!running);
    m_preflightBtn->setEnabled(!running);
    m_runAllBtn->setEnabled(!running);
    m_runNextBtn->setEnabled(!running);
    m_runSelectedBtn->setEnabled(!running);
    m_rollbackStepBtn->setEnabled(!running && hasRollbackable);
    m_rollbackAllBtn->setEnabled(!running && hasRollbackable);
    m_resetBtn->setEnabled(!running);
    m_stopBtn->setEnabled(running);
    if (!running)
        m_progressBar->hide();
}

void DeployExecutePage::refreshUiFromRecords()
{
    const Theme &theme = Theme::workbench();
    if (m_currentPlanIdx >= 0 && m_currentPlanIdx < m_plans.size())
        m_flowWidget->setPlanAndRecords(m_plans.at(m_currentPlanIdx), m_records);
    else
        m_flowWidget->setPlanAndRecords(dep::DeployPlan{}, {});

    int okCnt = 0;
    int failCnt = 0;
    int pendCnt = 0;
    qint64 totalMs = 0;

    m_recordTable->setRowCount(m_records.size());
    for (int i = 0; i < m_records.size(); ++i) {
        const dep::StepExecutionRecord &r = m_records.at(i);
        m_recordTable->setRowHeight(i, 25);
        if (r.state == dep::StepRunState::Success)
            ++okCnt;
        else if (r.state == dep::StepRunState::Failed)
            ++failCnt;
        else if (r.state == dep::StepRunState::Pending || r.state == dep::StepRunState::Running)
            ++pendCnt;
        totalMs += r.elapsedMs;

        const QString no = r.hierarchyNo.isEmpty() ? QString::number(i + 1) : r.hierarchyNo;
        m_recordTable->setItem(i, 0, makeCell(no, Qt::AlignCenter));
        QTableWidgetItem *nameIt = makeCell(r.stepName);
        if (!r.groupPath.isEmpty())
            nameIt->setToolTip(QStringLiteral("所属大流程：%1").arg(r.groupPath));
        m_recordTable->setItem(i, 1, nameIt);
        m_recordTable->setItem(i, 2, makeCell(dep::stepTypeName(r.type), Qt::AlignCenter));

        QTableWidgetItem *stIt = makeCell(dep::stepRunStateName(r.state), Qt::AlignCenter);
        stIt->setForeground(QBrush(stateColor(r.state, theme)));
        m_recordTable->setItem(i, 3, stIt);

        m_recordTable->setItem(i, 4, makeCell(r.startTime.isValid() ? r.startTime.toString(QStringLiteral("HH:mm:ss")) : QStringLiteral("—"), Qt::AlignCenter));
        m_recordTable->setItem(i, 5, makeCell(r.endTime.isValid() ? r.endTime.toString(QStringLiteral("HH:mm:ss")) : QStringLiteral("—"), Qt::AlignCenter));
        m_recordTable->setItem(i, 6, makeCell(r.startTime.isValid() ? QStringLiteral("%1 ms").arg(r.elapsedMs) : QStringLiteral("—"), Qt::AlignRight | Qt::AlignVCenter));
        m_recordTable->setItem(i, 7, makeCell(QString::number(r.filesProcessed), Qt::AlignCenter));
        m_recordTable->setItem(i, 8, makeCell(r.summary));
    }

    m_statTotal->setText(QStringLiteral("总步骤: %1").arg(m_records.size()));
    m_statSuccess->setText(QStringLiteral("成功: %1").arg(okCnt));
    m_statFailed->setText(QStringLiteral("失败: %1").arg(failCnt));
    m_statPending->setText(QStringLiteral("待执行: %1").arg(pendCnt));
    m_statElapsed->setText(QStringLiteral("总耗时: %1 ms").arg(totalMs));
    if (!m_lastBackupDir.isEmpty() && QDir(m_lastBackupDir).exists()) {
        m_backupLabel->setText(QStringLiteral("备份：%1").arg(m_lastBackupDir));
        m_backupLabel->setToolTip(m_lastBackupDir);
    } else {
        m_backupLabel->setText(QStringLiteral("覆盖前备份：开启时自动归档至隔离目录"));
    }
    updateRunningUi();
}

void DeployExecutePage::refreshTheme()
{
    refreshUiFromRecords();
    if (m_flowWidget)
        m_flowWidget->update();
}

void DeployExecutePage::appendLogLine(const QString &line)
{
    m_logView->appendPlainText(line);
}

void DeployExecutePage::exportExecutionLog()
{
    const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("导出部署执行日志"),
                                                      QStringLiteral("deploy_execution.log"),
                                                      QStringLiteral("日志文件 (*.log *.txt);;所有文件 (*)"));
    if (path.isEmpty())
        return;
    QSaveFile sf(path);
    if (!sf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        m_services.showStatus(StatusState::Error, QStringLiteral("无法保存执行日志"));
        return;
    }
    sf.write(m_logView->toPlainText().toUtf8());
    sf.commit();
    m_services.logSuccess(QStringLiteral("已导出部署执行日志：%1").arg(path));
    m_services.showStatus(StatusState::Success, QStringLiteral("已导出部署执行日志"));
}

} // namespace tw
