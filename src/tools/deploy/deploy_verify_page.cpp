#include "tools/deploy/deploy_verify_page.h"

#include "shell/frozen_views.h"
#include "shell/page_chrome.h"
#include "shell/theme.h"

#include <QBrush>
#include <QComboBox>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMutexLocker>
#include <QPushButton>
#include <QSaveFile>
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

QColor verifyStatusColor(dep::VerifyItemStatus st, const Theme &theme)
{
    switch (st) {
    case dep::VerifyItemStatus::Pass: return theme.statusSuccess;
    case dep::VerifyItemStatus::Mismatch: return theme.danger;
    case dep::VerifyItemStatus::Missing: return theme.danger;
    case dep::VerifyItemStatus::Overridden: return theme.primary;
    case dep::VerifyItemStatus::Error: return theme.accent;
    }
    return theme.textMuted;
}

QString shortDigest(const QString &digest)
{
    if (digest.isEmpty())
        return QStringLiteral("—");
    if (digest.size() == 32) {
        bool isHex = true;
        for (const QChar &ch : digest) {
            if (!((ch >= QLatin1Char('0') && ch <= QLatin1Char('9'))
                  || (ch >= QLatin1Char('a') && ch <= QLatin1Char('f'))
                  || (ch >= QLatin1Char('A') && ch <= QLatin1Char('F')))) {
                isHex = false;
                break;
            }
        }
        if (isHex)
            return digest.left(12);
    }
    if (digest.size() > 28)
        return digest.left(25) + QStringLiteral("...");
    return digest;
}

} // namespace

DeployVerifyPage::DeployVerifyPage(const ToolServices &services, QWidget *parent)
    : QWidget(parent)
    , m_services(services)
    , m_runner(new TaskRunner(services, this))
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(8, 6, 8, 4);
    root->setSpacing(5);

    // ---- 顶部校验操作栏 ----
    auto *ctrlRow = new QHBoxLayout;
    ctrlRow->setContentsMargins(0, 0, 0, 0);
    ctrlRow->setSpacing(6);

    m_planCombo = new QComboBox;
    m_planCombo->setMinimumWidth(195);
    m_fullVerifyBtn = ui::makeActionButton(QStringLiteral("全量校验（含覆盖推演）"), QStringLiteral("compare"));
    m_stepCombo = new QComboBox;
    m_stepCombo->setMinimumWidth(175);
    m_singleVerifyBtn = ui::makeActionButton(QStringLiteral("单步校验"), QStringLiteral("refresh"));
    QPushButton *exportBtn = ui::makeActionButton(QStringLiteral("导出报告"), QStringLiteral("export"));

    ctrlRow->addWidget(ui::makeLabel(QStringLiteral("方案:"), "fieldLabel"));
    ctrlRow->addWidget(m_planCombo);
    ctrlRow->addWidget(m_fullVerifyBtn);
    ctrlRow->addSpacing(6);
    ctrlRow->addWidget(ui::makeLabel(QStringLiteral("单步:"), "fieldLabel"));
    ctrlRow->addWidget(m_stepCombo);
    ctrlRow->addWidget(m_singleVerifyBtn);
    ctrlRow->addStretch(1);
    ctrlRow->addWidget(exportBtn);
    root->addLayout(ctrlRow);

    // ---- KPI 汇总与过滤条 ----
    auto *summaryBar = new QFrame;
    summaryBar->setObjectName(QStringLiteral("summaryBar"));
    auto *sumRow = new QHBoxLayout(summaryBar);
    sumRow->setContentsMargins(8, 4, 8, 4);
    sumRow->setSpacing(6);

    auto makeBadge = [](const QString &text, const char *role) {
        QLabel *lbl = ui::makeLabel(text, role);
        lbl->setWordWrap(false);
        return lbl;
    };
    m_statTotal = makeBadge(QStringLiteral("总计: 0"), "statTotal");
    m_statPass = makeBadge(QStringLiteral("通过: 0 (0%)"), "statSame");
    m_statMismatch = makeBadge(QStringLiteral("不一致: 0"), "statDiff");
    m_statMissing = makeBadge(QStringLiteral("缺失: 0"), "statRight");
    m_statOverridden = makeBadge(QStringLiteral("已覆盖: 0"), "statLeft");
    m_statElapsed = makeBadge(QStringLiteral("耗时: —"), "hint");

    m_filterAllBtn = new QPushButton(QStringLiteral("全部"));
    m_filterAbnormalBtn = new QPushButton(QStringLiteral("仅异常"));
    m_filterOverriddenBtn = new QPushButton(QStringLiteral("已覆盖"));
    for (QPushButton *b : {m_filterAllBtn, m_filterAbnormalBtn, m_filterOverriddenBtn})
        b->setCheckable(true);
    m_filterAllBtn->setChecked(true);

    m_searchEdit = new QLineEdit;
    m_searchEdit->setPlaceholderText(QStringLiteral("检索路径或步骤..."));
    m_searchEdit->setClearButtonEnabled(true);
    m_searchEdit->setFixedWidth(150);

    sumRow->addWidget(m_statTotal);
    sumRow->addWidget(m_statPass);
    sumRow->addWidget(m_statMismatch);
    sumRow->addWidget(m_statMissing);
    sumRow->addWidget(m_statOverridden);
    sumRow->addWidget(m_statElapsed);
    sumRow->addStretch(1);
    sumRow->addWidget(m_filterAllBtn);
    sumRow->addWidget(m_filterAbnormalBtn);
    sumRow->addWidget(m_filterOverriddenBtn);
    sumRow->addWidget(m_searchEdit);
    root->addWidget(summaryBar);

    // ---- 逐文件 MD5 校验明细表 ----
    m_table = new FrozenColumnTableWidget(2);
    m_table->setAccessibleName(QStringLiteral("部署校验结果明细表"));
    ui::configureDataTable(m_table,
                           {QStringLiteral("#"),
                            QStringLiteral("来源步骤"),
                            QStringLiteral("目标文件路径"),
                            QStringLiteral("预期值/MD5"),
                            QStringLiteral("实际值/MD5"),
                            QStringLiteral("校验结论"),
                            QStringLiteral("详细说明")});
    m_table->setColumnWidth(0, 42);
    m_table->setColumnWidth(1, 165);
    m_table->setColumnWidth(2, 260);
    m_table->setColumnWidth(3, 112);
    m_table->setColumnWidth(4, 112);
    m_table->setColumnWidth(5, 86);
    m_table->setColumnWidth(6, 240);
    m_table->syncFrozenColumns();
    root->addWidget(m_table, 1);

    // ---- 信号连接 ----
    connect(m_planCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (!m_loadingUi)
            selectPlanIndex(idx);
    });
    connect(m_fullVerifyBtn, &QPushButton::clicked, this, &DeployVerifyPage::startFullVerify);
    connect(m_singleVerifyBtn, &QPushButton::clicked, this, &DeployVerifyPage::startSingleVerify);
    connect(exportBtn, &QPushButton::clicked, this, &DeployVerifyPage::exportReport);

    connect(m_filterAllBtn, &QPushButton::clicked, this, [this]() { setFilterMode(FilterMode::All); });
    connect(m_filterAbnormalBtn, &QPushButton::clicked, this, [this]() { setFilterMode(FilterMode::AbnormalOnly); });
    connect(m_filterOverriddenBtn, &QPushButton::clicked, this, [this]() { setFilterMode(FilterMode::OverriddenOnly); });
    connect(m_searchEdit, &QLineEdit::textChanged, this, [this](const QString &) { rebuildTable(); });

    connect(m_runner, &TaskRunner::finished, this, [this](bool success, bool canceled, const QString &) {
        if (success && !canceled) {
            QMutexLocker lock(&m_resultMutex);
            m_result = m_pendingResult;
        }
        updateRunningUi();
        if (success && !canceled) {
            rebuildTable();
            updateSummaryBar();
        }
    });
}

void DeployVerifyPage::setPlans(const QVector<dep::DeployPlan> &plans, int currentPlanIdx)
{
    m_plans = plans;
    m_loadingUi = true;
    m_planCombo->clear();
    for (const dep::DeployPlan &p : m_plans)
        m_planCombo->addItem(QStringLiteral("%1 (%2步)").arg(p.name).arg(dep::countPlanLeafSteps(p)));
    const int idx = (currentPlanIdx >= 0 && currentPlanIdx < m_plans.size())
        ? currentPlanIdx
        : (m_plans.isEmpty() ? -1 : 0);
    if (idx >= 0)
        m_planCombo->setCurrentIndex(idx);
    m_loadingUi = false;
    selectPlanIndex(idx);
}

void DeployVerifyPage::selectPlanIndex(int index)
{
    m_currentPlanIdx = (index >= 0 && index < m_plans.size()) ? index : -1;
    rebuildStepCombo();
}

void DeployVerifyPage::rebuildStepCombo()
{
    m_stepCombo->clear();
    if (m_currentPlanIdx < 0 || m_currentPlanIdx >= m_plans.size())
        return;
    const QVector<dep::FlattenedStep> flat = dep::flattenPlanSteps(m_plans.at(m_currentPlanIdx));
    for (const dep::FlattenedStep &fs : flat) {
        m_stepCombo->addItem(QStringLiteral("#%1 %2").arg(fs.hierarchyNo, fs.step.name), fs.flatIndex);
    }
}

bool DeployVerifyPage::isRunning() const
{
    return m_runner->isRunning();
}

void DeployVerifyPage::abort()
{
    m_runner->abort();
    updateRunningUi();
}

void DeployVerifyPage::startFullVerify()
{
    if (m_runner->isRunning() || m_currentPlanIdx < 0 || m_currentPlanIdx >= m_plans.size())
        return;
    const dep::DeployPlan plan = m_plans.at(m_currentPlanIdx);
    m_runner->start(QStringLiteral("全量部署结果 MD5 校验中"),
                    [this, plan](TaskControl &ctl, QString *) -> bool {
                        dep::VerifyResult r = dep::verifyFullPlan(
                            plan, [&ctl]() { return ctl.isCancelRequested(); });
                        QMutexLocker lock(&m_resultMutex);
                        m_pendingResult = std::move(r);
                        return !ctl.isCancelRequested();
                    });
    updateRunningUi();
}

void DeployVerifyPage::startSingleVerify()
{
    if (m_runner->isRunning() || m_currentPlanIdx < 0 || m_currentPlanIdx >= m_plans.size())
        return;
    const int stepIdx = m_stepCombo->currentData().toInt();
    const dep::DeployPlan plan = m_plans.at(m_currentPlanIdx);
    if (stepIdx < 0 || stepIdx >= dep::countPlanLeafSteps(plan))
        return;
    m_runner->start(QStringLiteral("单步校验 %1 中").arg(m_stepCombo->currentText()),
                    [this, plan, stepIdx](TaskControl &ctl, QString *) -> bool {
                        dep::VerifyResult r = dep::verifySingleStep(
                            plan, stepIdx, [&ctl]() { return ctl.isCancelRequested(); });
                        QMutexLocker lock(&m_resultMutex);
                        m_pendingResult = std::move(r);
                        return !ctl.isCancelRequested();
                    });
    updateRunningUi();
}

void DeployVerifyPage::verifyFullSyncForTest()
{
    if (m_currentPlanIdx < 0 || m_currentPlanIdx >= m_plans.size())
        return;
    m_result = dep::verifyFullPlan(m_plans.at(m_currentPlanIdx));
    rebuildTable();
    updateSummaryBar();
}

void DeployVerifyPage::verifySingleSyncForTest(int stepIndex)
{
    if (m_currentPlanIdx < 0 || m_currentPlanIdx >= m_plans.size())
        return;
    m_result = dep::verifySingleStep(m_plans.at(m_currentPlanIdx), stepIndex);
    rebuildTable();
    updateSummaryBar();
}

void DeployVerifyPage::setFilterMode(FilterMode mode)
{
    m_filter = mode;
    m_filterAllBtn->setChecked(mode == FilterMode::All);
    m_filterAbnormalBtn->setChecked(mode == FilterMode::AbnormalOnly);
    m_filterOverriddenBtn->setChecked(mode == FilterMode::OverriddenOnly);
    rebuildTable();
}

void DeployVerifyPage::updateRunningUi()
{
    const bool running = m_runner->isRunning();
    m_planCombo->setEnabled(!running);
    m_stepCombo->setEnabled(!running);
    m_fullVerifyBtn->setEnabled(!running);
    m_singleVerifyBtn->setEnabled(!running);
}

void DeployVerifyPage::updateSummaryBar()
{
    const int activeTotal = m_result.passCount + m_result.mismatchCount + m_result.missingCount + m_result.errorCount;
    const double pct = activeTotal > 0 ? (100.0 * m_result.passCount / activeTotal) : 100.0;
    const int abnormal = m_result.mismatchCount + m_result.missingCount + m_result.errorCount;

    m_statTotal->setText(QStringLiteral("总计: %1").arg(m_result.items.size()));
    m_statPass->setText(QStringLiteral("通过: %1 (%2%)")
                            .arg(m_result.passCount)
                            .arg(QString::number(pct, 'f', activeTotal > 0 ? 1 : 0)));
    m_statMismatch->setText(QStringLiteral("不一致: %1").arg(m_result.mismatchCount));
    m_statMissing->setText(QStringLiteral("缺失: %1").arg(m_result.missingCount));
    m_statOverridden->setText(QStringLiteral("已覆盖: %1").arg(m_result.overriddenCount));
    m_statElapsed->setText(QStringLiteral("耗时: %1 ms").arg(m_result.elapsedMs));

    m_services.showStatus(abnormal == 0 ? StatusState::Success : StatusState::Error,
                          QStringLiteral("%1完成：通过 %2，不一致 %3，缺失 %4，已覆盖 %5")
                              .arg(m_result.isFullVerify ? QStringLiteral("全量校验") : QStringLiteral("单步校验"))
                              .arg(m_result.passCount)
                              .arg(m_result.mismatchCount)
                              .arg(m_result.missingCount)
                              .arg(m_result.overriddenCount));
}

void DeployVerifyPage::rebuildTable()
{
    const Theme &theme = Theme::workbench();
    const QString kw = m_searchEdit->text().trimmed();

    QFont mono = m_table->font();
    mono.setFamily(QStringLiteral("DejaVu Sans Mono"));
    mono.setStyleHint(QFont::Monospace);
    mono.setPixelSize(11);

    m_table->setRowCount(0);
    int visible = 0;
    for (const dep::VerifyItem &it : m_result.items) {
        if (m_filter == FilterMode::AbnormalOnly
            && (it.status == dep::VerifyItemStatus::Pass || it.status == dep::VerifyItemStatus::Overridden)) {
            continue;
        }
        if (m_filter == FilterMode::OverriddenOnly && it.status != dep::VerifyItemStatus::Overridden)
            continue;
        if (!kw.isEmpty()
            && !it.targetPath.contains(kw, Qt::CaseInsensitive)
            && !it.sourceStepName.contains(kw, Qt::CaseInsensitive)
            && !it.detail.contains(kw, Qt::CaseInsensitive)) {
            continue;
        }

        const int row = visible++;
        m_table->insertRow(row);
        m_table->setRowHeight(row, 26);

        m_table->setItem(row, 0, makeCell(QString::number(row + 1), Qt::AlignCenter));
        const QString no = it.sourceHierarchyNo.isEmpty()
            ? QString::number(it.sourceStepIndex + 1)
            : it.sourceHierarchyNo;
        QTableWidgetItem *srcStepIt = makeCell(QStringLiteral("#%1 %2").arg(no, it.sourceStepName));
        if (!it.sourceGroupPath.isEmpty())
            srcStepIt->setToolTip(QStringLiteral("所属大流程：%1").arg(it.sourceGroupPath));
        m_table->setItem(row, 1, srcStepIt);
        m_table->setItem(row, 2, makeCell(it.targetPath));

        QTableWidgetItem *expIt = makeCell(shortDigest(it.expectedDigest), Qt::AlignCenter);
        expIt->setFont(mono);
        if (!it.expectedDigest.isEmpty())
            expIt->setToolTip(QStringLiteral("预期：%1\n来源：%2").arg(it.expectedDigest, it.sourcePath));
        m_table->setItem(row, 3, expIt);

        QTableWidgetItem *actIt = makeCell(shortDigest(it.actualDigest), Qt::AlignCenter);
        actIt->setFont(mono);
        if (!it.actualDigest.isEmpty())
            actIt->setToolTip(QStringLiteral("实际：%1").arg(it.actualDigest));
        if (it.status == dep::VerifyItemStatus::Pass)
            actIt->setForeground(QBrush(theme.statusSuccess));
        else if (it.status == dep::VerifyItemStatus::Mismatch)
            actIt->setForeground(QBrush(theme.danger));
        m_table->setItem(row, 4, actIt);

        QTableWidgetItem *stIt = makeCell(dep::verifyStatusName(it.status), Qt::AlignCenter);
        stIt->setForeground(QBrush(verifyStatusColor(it.status, theme)));
        m_table->setItem(row, 5, stIt);

        m_table->setItem(row, 6, makeCell(it.detail));
    }
}

void DeployVerifyPage::exportReport()
{
    if (m_currentPlanIdx < 0 || m_currentPlanIdx >= m_plans.size())
        return;
    const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("导出部署校验报告"),
                                                      QStringLiteral("deploy_verify_report.txt"),
                                                      QStringLiteral("文本报告 (*.txt *.tsv);;所有文件 (*)"));
    if (path.isEmpty())
        return;
    const QString text = dep::formatVerifyReport(m_plans.at(m_currentPlanIdx), m_result);
    QSaveFile sf(path);
    if (!sf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        m_services.showStatus(StatusState::Error, QStringLiteral("无法导出校验报告"));
        return;
    }
    sf.write(text.toUtf8());
    sf.commit();
    m_services.logSuccess(QStringLiteral("已导出部署校验报告：%1").arg(path));
    m_services.showStatus(StatusState::Success, QStringLiteral("已导出部署校验报告"));
}

} // namespace tw
