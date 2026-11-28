#include "tools/deploy/deploy_config_page.h"

#include "shell/page_chrome.h"
#include "shell/theme.h"

#include <QBrush>
#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSplitter>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QUuid>
#include <QVBoxLayout>

namespace tw {
namespace {

QTableWidgetItem *makeCell(const QString &text, Qt::Alignment align = Qt::AlignLeft | Qt::AlignVCenter)
{
    auto *it = new QTableWidgetItem(text);
    it->setTextAlignment(static_cast<int>(align));
    return it;
}

} // namespace

DeployConfigPage::DeployConfigPage(const ToolServices &services, QWidget *parent)
    : QWidget(parent)
    , m_services(services)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(8, 6, 8, 4);
    root->setSpacing(6);

    QSplitter *splitter = ui::makeSplitter(Qt::Horizontal, this);

    // ---- 左侧：部署方案列表 ----
    auto *leftPane = new QWidget;
    auto *leftLayout = new QVBoxLayout(leftPane);
    leftLayout->setContentsMargins(0, 0, 4, 0);
    leftLayout->setSpacing(5);

    auto *planBtnRow = new QHBoxLayout;
    planBtnRow->setContentsMargins(0, 0, 0, 0);
    planBtnRow->setSpacing(4);
    QPushButton *addPlanBtn = ui::makeActionButton(QStringLiteral("新建"), QStringLiteral("add"));
    QPushButton *delPlanBtn = ui::makeActionButton(QStringLiteral("删除"), QStringLiteral("delete"));
    QPushButton *sampleBtn = ui::makeActionButton(QStringLiteral("示例"), QStringLiteral("refresh"));
    sampleBtn->setToolTip(QStringLiteral("一键生成 4 步可运行的平台升级演示方案（含同名文件覆盖场景）"));
    planBtnRow->addWidget(addPlanBtn);
    planBtnRow->addWidget(delPlanBtn);
    planBtnRow->addWidget(sampleBtn);
    planBtnRow->addStretch(1);

    leftLayout->addWidget(ui::makeLabel(QStringLiteral("部署方案列表"), "paneTitle"));
    leftLayout->addLayout(planBtnRow);

    m_planTable = new QTableWidget;
    m_planTable->setAccessibleName(QStringLiteral("部署方案列表"));
    ui::configureDataTable(m_planTable, {QStringLiteral("方案名称"), QStringLiteral("步骤")});
    m_planTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_planTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
    m_planTable->setColumnWidth(1, 50);
    leftLayout->addWidget(m_planTable, 1);

    auto *ioRow = new QHBoxLayout;
    ioRow->setContentsMargins(0, 0, 0, 0);
    ioRow->setSpacing(4);
    QPushButton *importBtn = ui::makeActionButton(QStringLiteral("导入 JSON"), QStringLiteral("folder"));
    QPushButton *exportBtn = ui::makeActionButton(QStringLiteral("导出 JSON"), QStringLiteral("export"));
    ioRow->addWidget(importBtn);
    ioRow->addWidget(exportBtn);
    ioRow->addStretch(1);
    leftLayout->addLayout(ioRow);

    leftPane->setMinimumWidth(215);
    leftPane->setMaximumWidth(280);

    // ---- 右侧：步骤编排表 + 流程属性编辑器 ----
    auto *rightPane = new QWidget;
    auto *rightLayout = new QVBoxLayout(rightPane);
    rightLayout->setContentsMargins(4, 0, 0, 0);
    rightLayout->setSpacing(5);

    auto *metaRow = new QHBoxLayout;
    metaRow->setContentsMargins(0, 0, 0, 0);
    metaRow->setSpacing(6);
    m_planNameEdit = new QLineEdit;
    m_planNameEdit->setPlaceholderText(QStringLiteral("输入部署方案名称..."));
    m_stopOnErrorCheck = new QCheckBox(QStringLiteral("遇错中止"));
    m_stopOnErrorCheck->setChecked(true);
    m_autoBackupCheck = new QCheckBox(QStringLiteral("覆盖前备份"));
    m_autoBackupCheck->setChecked(true);
    QPushButton *saveMetaBtn = ui::makeActionButton(QStringLiteral("保存方案"), QStringLiteral("save"));
    metaRow->addWidget(ui::makeLabel(QStringLiteral("方案名:"), "fieldLabel"));
    metaRow->addWidget(m_planNameEdit, 1);
    metaRow->addWidget(m_stopOnErrorCheck);
    metaRow->addWidget(m_autoBackupCheck);
    metaRow->addWidget(saveMetaBtn);
    rightLayout->addLayout(metaRow);

    auto *stepToolRow = new QHBoxLayout;
    stepToolRow->setContentsMargins(0, 0, 0, 0);
    stepToolRow->setSpacing(6);
    QPushButton *addStepBtn = ui::makeActionButton(QStringLiteral("新增流程"), QStringLiteral("add"));
    QPushButton *upStepBtn = new QPushButton(QStringLiteral("上移"));
    QPushButton *downStepBtn = new QPushButton(QStringLiteral("下移"));
    QPushButton *delStepBtn = ui::makeActionButton(QStringLiteral("删除流程"), QStringLiteral("delete"));
    stepToolRow->addWidget(ui::makeLabel(QStringLiteral("流程编排顺序"), "paneTitle"));
    stepToolRow->addStretch(1);
    stepToolRow->addWidget(addStepBtn);
    stepToolRow->addWidget(upStepBtn);
    stepToolRow->addWidget(downStepBtn);
    stepToolRow->addWidget(delStepBtn);
    rightLayout->addLayout(stepToolRow);

    m_stepTable = new QTableWidget;
    m_stepTable->setAccessibleName(QStringLiteral("部署流程步骤表"));
    ui::configureDataTable(m_stepTable,
                           {QStringLiteral("#"),
                            QStringLiteral("启用"),
                            QStringLiteral("流程类型"),
                            QStringLiteral("流程名称"),
                            QStringLiteral("源路径"),
                            QStringLiteral("目标路径"),
                            QStringLiteral("策略")});
    m_stepTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
    m_stepTable->setColumnWidth(0, 38);
    m_stepTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
    m_stepTable->setColumnWidth(1, 46);
    m_stepTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Fixed);
    m_stepTable->setColumnWidth(2, 78);
    m_stepTable->setColumnWidth(3, 155);
    m_stepTable->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
    m_stepTable->horizontalHeader()->setSectionResizeMode(5, QHeaderView::Stretch);
    m_stepTable->horizontalHeader()->setSectionResizeMode(6, QHeaderView::Fixed);
    m_stepTable->setColumnWidth(6, 92);
    rightLayout->addWidget(m_stepTable, 1);

    // ---- 底部步骤属性配置卡片 ----
    QFrame *editorCard = ui::makeCard();
    auto *grid = new QGridLayout(editorCard);
    grid->setContentsMargins(10, 8, 10, 8);
    grid->setHorizontalSpacing(8);
    grid->setVerticalSpacing(6);

    m_stepTypeCombo = new QComboBox;
    m_stepTypeCombo->addItem(QStringLiteral("解压缩"), static_cast<int>(dep::StepType::ExtractArchive));
    m_stepTypeCombo->addItem(QStringLiteral("目录拷贝"), static_cast<int>(dep::StepType::CopyDirectory));
    m_stepTypeCombo->addItem(QStringLiteral("文件拷贝"), static_cast<int>(dep::StepType::CopyFile));

    m_stepNameEdit = new QLineEdit;
    m_stepNameEdit->setPlaceholderText(QStringLiteral("例如：解压总安装包 / 拷贝 dirA 到 var"));
    m_stepEnabledCheck = new QCheckBox(QStringLiteral("启用"));
    m_stepEnabledCheck->setChecked(true);
    m_stepOverwriteCheck = new QCheckBox(QStringLiteral("允许覆盖"));
    m_stepOverwriteCheck->setChecked(true);

    auto makeFieldLbl = [](const QString &text) {
        QLabel *l = ui::makeLabel(text, "fieldLabel");
        l->setWordWrap(false);
        return l;
    };

    m_srcLabel = makeFieldLbl(QStringLiteral("压缩包路径:"));
    m_srcEdit = new QLineEdit;
    m_srcEdit->setPlaceholderText(QStringLiteral("选择或输入路径，支持 ${EXTRACT_DIR} 引用上一步解压目录"));
    QPushButton *browseSrcBtn = ui::makeActionButton(QStringLiteral("浏览"), QStringLiteral("folder"));
    m_insertVarBtn = new QPushButton(QStringLiteral("+ ${EXTRACT_DIR}"));
    m_insertVarBtn->setToolTip(QStringLiteral("在源路径开头插入最近一次解压目标目录变量"));

    m_dstLabel = makeFieldLbl(QStringLiteral("解压目标目录:"));
    m_dstEdit = new QLineEdit;
    m_dstEdit->setPlaceholderText(QStringLiteral("输入或选择目标路径，例如 /home/nusp/var/"));
    QPushButton *browseDstBtn = ui::makeActionButton(QStringLiteral("浏览"), QStringLiteral("folder"));

    m_dirModeLabel = makeFieldLbl(QStringLiteral("拷贝方式:"));
    m_dirModeCombo = new QComboBox;
    m_dirModeCombo->addItem(QStringLiteral("合并目录内容到目标"), static_cast<int>(dep::DirCopyMode::MergeContents));
    m_dirModeCombo->addItem(QStringLiteral("连同源目录名一起拷贝"), static_cast<int>(dep::DirCopyMode::IncludeSelf));

    m_noteEdit = new QLineEdit;
    m_noteEdit->setPlaceholderText(QStringLiteral("可选备注（如覆盖说明、版本信息）"));
    m_previewLabel = ui::makeLabel(QStringLiteral("路径预览：—"), "code");
    m_previewLabel->setWordWrap(false);
    m_previewLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_previewLabel->setMinimumWidth(0);
    QPushButton *saveStepBtn = ui::makeActionButton(QStringLiteral("保存流程"), QStringLiteral("save"));

    grid->addWidget(makeFieldLbl(QStringLiteral("流程类型:")), 0, 0);
    grid->addWidget(m_stepTypeCombo, 0, 1);
    grid->addWidget(makeFieldLbl(QStringLiteral("流程名称:")), 0, 2);
    grid->addWidget(m_stepNameEdit, 0, 3, 1, 2);
    auto *flagBox = new QHBoxLayout;
    flagBox->setContentsMargins(0, 0, 0, 0);
    flagBox->setSpacing(8);
    flagBox->addWidget(m_stepEnabledCheck);
    flagBox->addWidget(m_stepOverwriteCheck);
    grid->addLayout(flagBox, 0, 5);

    grid->addWidget(m_srcLabel, 1, 0);
    grid->addWidget(m_srcEdit, 1, 1, 1, 3);
    grid->addWidget(browseSrcBtn, 1, 4);
    grid->addWidget(m_insertVarBtn, 1, 5);

    grid->addWidget(m_dstLabel, 2, 0);
    grid->addWidget(m_dstEdit, 2, 1, 1, 3);
    grid->addWidget(browseDstBtn, 2, 4);
    auto *modeBox = new QHBoxLayout;
    modeBox->setContentsMargins(0, 0, 0, 0);
    modeBox->setSpacing(4);
    modeBox->addWidget(m_dirModeLabel);
    modeBox->addWidget(m_dirModeCombo, 1);
    grid->addLayout(modeBox, 2, 5);

    grid->addWidget(makeFieldLbl(QStringLiteral("备注:")), 3, 0);
    grid->addWidget(m_noteEdit, 3, 1, 1, 2);
    grid->addWidget(m_previewLabel, 3, 3, 1, 2);
    grid->addWidget(saveStepBtn, 3, 5);
    grid->setColumnStretch(3, 1);
    rightLayout->addWidget(editorCard);

    splitter->addWidget(leftPane);
    splitter->addWidget(rightPane);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({230, 900});
    root->addWidget(splitter, 1);

    // ---- 信号连接 ----
    connect(addPlanBtn, &QPushButton::clicked, this, &DeployConfigPage::addPlan);
    connect(delPlanBtn, &QPushButton::clicked, this, &DeployConfigPage::deletePlan);
    connect(sampleBtn, &QPushButton::clicked, this, [this]() { loadSamplePlan(); });
    connect(importBtn, &QPushButton::clicked, this, &DeployConfigPage::importPlan);
    connect(exportBtn, &QPushButton::clicked, this, &DeployConfigPage::exportPlan);
    connect(saveMetaBtn, &QPushButton::clicked, this, &DeployConfigPage::savePlanMeta);

    connect(addStepBtn, &QPushButton::clicked, this, &DeployConfigPage::addStep);
    connect(upStepBtn, &QPushButton::clicked, this, [this]() { moveStep(-1); });
    connect(downStepBtn, &QPushButton::clicked, this, [this]() { moveStep(1); });
    connect(delStepBtn, &QPushButton::clicked, this, &DeployConfigPage::deleteStep);
    connect(saveStepBtn, &QPushButton::clicked, this, &DeployConfigPage::saveCurrentStep);
    connect(browseSrcBtn, &QPushButton::clicked, this, &DeployConfigPage::browseSource);
    connect(browseDstBtn, &QPushButton::clicked, this, &DeployConfigPage::browseTarget);
    connect(m_insertVarBtn, &QPushButton::clicked, this, [this]() {
        const QString cur = m_srcEdit->text().trimmed();
        if (!cur.startsWith(QStringLiteral("${EXTRACT_DIR}")))
            m_srcEdit->setText(QStringLiteral("${EXTRACT_DIR}/") + cur);
        m_srcEdit->setFocus();
    });

    connect(m_planTable, &QTableWidget::currentCellChanged, this, [this](int row, int, int, int) {
        if (!m_loadingUi && row >= 0)
            selectPlan(row);
    });
    connect(m_stepTable, &QTableWidget::currentCellChanged, this, [this](int row, int, int, int) {
        if (!m_loadingUi && row >= 0)
            loadStepIntoEditor(row);
    });
    connect(m_stepTypeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        updateEditorVisibility();
        updatePreviewLabel();
    });
    connect(m_dirModeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        updatePreviewLabel();
    });
    connect(m_srcEdit, &QLineEdit::textChanged, this, [this](const QString &) { updatePreviewLabel(); });
    connect(m_dstEdit, &QLineEdit::textChanged, this, [this](const QString &) { updatePreviewLabel(); });

    reloadPlans();
}

void DeployConfigPage::reloadPlans()
{
    m_plans = dep::loadDeployPlans(m_services.dataDir());
    if (m_plans.isEmpty()) {
        dep::DeployPlan defPlan;
        defPlan.id = QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
        defPlan.name = QStringLiteral("默认平台部署方案");
        defPlan.stopOnError = true;
        defPlan.autoBackup = true;
        m_plans.append(defPlan);
    }
    rebuildPlanTable();
    selectPlan(0);
    emit plansChanged(m_plans, m_currentPlanIdx);
}

bool DeployConfigPage::loadSamplePlan()
{
    dep::DeployPlan sample;
    QString err;
    if (!dep::createSampleDeployPlan(m_services.dataDir(), &sample, &err)) {
        m_services.logError(err);
        m_services.showStatus(StatusState::Error, err);
        return false;
    }

    int existingIdx = -1;
    for (int i = 0; i < m_plans.size(); ++i) {
        if (m_plans.at(i).id == sample.id) {
            existingIdx = i;
            break;
        }
    }
    if (existingIdx >= 0) {
        m_plans[existingIdx] = sample;
        m_currentPlanIdx = existingIdx;
    } else {
        m_plans.append(sample);
        m_currentPlanIdx = m_plans.size() - 1;
    }

    rebuildPlanTable();
    selectPlan(m_currentPlanIdx);
    persistAndNotify(QStringLiteral("已载入 4 步平台升级演示方案（可直接切换到“执行监控”全量或单步运行）"));
    return true;
}

void DeployConfigPage::rebuildPlanTable()
{
    m_loadingUi = true;
    m_planTable->setRowCount(0);
    for (int i = 0; i < m_plans.size(); ++i) {
        const dep::DeployPlan &p = m_plans.at(i);
        m_planTable->insertRow(i);
        m_planTable->setRowHeight(i, 26);
        m_planTable->setItem(i, 0, makeCell(p.name));
        m_planTable->setItem(i, 1, makeCell(QString::number(p.steps.size()), Qt::AlignCenter));
    }
    if (m_currentPlanIdx >= 0 && m_currentPlanIdx < m_planTable->rowCount())
        m_planTable->selectRow(m_currentPlanIdx);
    m_loadingUi = false;
}

void DeployConfigPage::selectPlan(int planIndex)
{
    if (planIndex < 0 || planIndex >= m_plans.size()) {
        m_currentPlanIdx = -1;
        m_currentStepIdx = -1;
        return;
    }
    m_currentPlanIdx = planIndex;
    const dep::DeployPlan &p = m_plans.at(planIndex);
    m_loadingUi = true;
    m_planNameEdit->setText(p.name);
    m_stopOnErrorCheck->setChecked(p.stopOnError);
    m_autoBackupCheck->setChecked(p.autoBackup);
    m_planTable->selectRow(planIndex);
    m_loadingUi = false;

    rebuildStepTable();
    loadStepIntoEditor(p.steps.isEmpty() ? -1 : 0);
    emit plansChanged(m_plans, m_currentPlanIdx);
}

void DeployConfigPage::rebuildStepTable()
{
    const Theme &theme = Theme::workbench();
    m_loadingUi = true;
    m_stepTable->setRowCount(0);
    if (m_currentPlanIdx >= 0 && m_currentPlanIdx < m_plans.size()) {
        const dep::DeployPlan &p = m_plans.at(m_currentPlanIdx);
        for (int i = 0; i < p.steps.size(); ++i) {
            const dep::DeployStep &s = p.steps.at(i);
            m_stepTable->insertRow(i);
            m_stepTable->setRowHeight(i, 26);
            m_stepTable->setItem(i, 0, makeCell(QString::number(i + 1), Qt::AlignCenter));

            QTableWidgetItem *enIt = makeCell(s.enabled ? QStringLiteral("启用") : QStringLiteral("禁用"), Qt::AlignCenter);
            enIt->setForeground(QBrush(s.enabled ? theme.statusSuccess : theme.disabledText));
            m_stepTable->setItem(i, 1, enIt);

            QTableWidgetItem *typeIt = makeCell(dep::stepTypeName(s.type), Qt::AlignCenter);
            typeIt->setForeground(QBrush(theme.primary));
            m_stepTable->setItem(i, 2, typeIt);
            m_stepTable->setItem(i, 3, makeCell(s.name));
            m_stepTable->setItem(i, 4, makeCell(s.sourcePath));
            m_stepTable->setItem(i, 5, makeCell(s.targetPath));

            QString policy;
            if (s.type == dep::StepType::CopyDirectory)
                policy = dep::dirCopyModeName(s.dirCopyMode);
            else if (s.type == dep::StepType::CopyFile)
                policy = s.overwrite ? QStringLiteral("覆盖写入") : QStringLiteral("跳过已有");
            else
                policy = QStringLiteral("安全解压");
            m_stepTable->setItem(i, 6, makeCell(policy, Qt::AlignCenter));
        }
        if (m_currentStepIdx >= 0 && m_currentStepIdx < m_stepTable->rowCount())
            m_stepTable->selectRow(m_currentStepIdx);
    }
    m_loadingUi = false;
}

void DeployConfigPage::loadStepIntoEditor(int stepIndex)
{
    m_currentStepIdx = stepIndex;
    if (m_currentPlanIdx < 0 || m_currentPlanIdx >= m_plans.size()
        || stepIndex < 0 || stepIndex >= m_plans.at(m_currentPlanIdx).steps.size()) {
        m_stepNameEdit->clear();
        m_srcEdit->clear();
        m_dstEdit->clear();
        m_noteEdit->clear();
        updateEditorVisibility();
        updatePreviewLabel();
        return;
    }

    const dep::DeployStep &s = m_plans.at(m_currentPlanIdx).steps.at(stepIndex);
    m_loadingUi = true;
    const int tIdx = m_stepTypeCombo->findData(static_cast<int>(s.type));
    if (tIdx >= 0)
        m_stepTypeCombo->setCurrentIndex(tIdx);
    m_stepNameEdit->setText(s.name);
    m_stepEnabledCheck->setChecked(s.enabled);
    m_stepOverwriteCheck->setChecked(s.overwrite);
    m_srcEdit->setText(s.sourcePath);
    m_dstEdit->setText(s.targetPath);
    const int mIdx = m_dirModeCombo->findData(static_cast<int>(s.dirCopyMode));
    if (mIdx >= 0)
        m_dirModeCombo->setCurrentIndex(mIdx);
    m_noteEdit->setText(s.note);
    m_stepTable->selectRow(stepIndex);
    m_loadingUi = false;

    updateEditorVisibility();
    updatePreviewLabel();
}

void DeployConfigPage::updateEditorVisibility()
{
    const auto type = static_cast<dep::StepType>(m_stepTypeCombo->currentData().toInt());
    if (type == dep::StepType::ExtractArchive) {
        m_srcLabel->setText(QStringLiteral("压缩包路径:"));
        m_dstLabel->setText(QStringLiteral("解压目标目录:"));
        m_insertVarBtn->setVisible(false);
        m_dirModeLabel->setVisible(false);
        m_dirModeCombo->setVisible(false);
    } else if (type == dep::StepType::CopyDirectory) {
        m_srcLabel->setText(QStringLiteral("源目录路径:"));
        m_dstLabel->setText(QStringLiteral("目标目录:"));
        m_insertVarBtn->setVisible(true);
        m_dirModeLabel->setVisible(true);
        m_dirModeCombo->setVisible(true);
    } else {
        m_srcLabel->setText(QStringLiteral("源文件路径:"));
        m_dstLabel->setText(QStringLiteral("目标目录/文件:"));
        m_insertVarBtn->setVisible(true);
        m_dirModeLabel->setVisible(false);
        m_dirModeCombo->setVisible(false);
    }
}

void DeployConfigPage::updatePreviewLabel()
{
    const auto type = static_cast<dep::StepType>(m_stepTypeCombo->currentData().toInt());
    const QString src = m_srcEdit->text().trimmed();
    const QString dst = m_dstEdit->text().trimmed();
    if (src.isEmpty() || dst.isEmpty()) {
        m_previewLabel->setText(QStringLiteral("落盘预览：请填写源路径与目标路径"));
        return;
    }
    if (type == dep::StepType::ExtractArchive) {
        m_previewLabel->setText(QStringLiteral("预览：%1 → %2/").arg(QFileInfo(src).fileName(), dst));
    } else if (type == dep::StepType::CopyDirectory) {
        const auto mode = static_cast<dep::DirCopyMode>(m_dirModeCombo->currentData().toInt());
        const QString dirName = QFileInfo(src).fileName();
        if (mode == dep::DirCopyMode::IncludeSelf)
            m_previewLabel->setText(QStringLiteral("预览：%1/* → %2/%1/*").arg(dirName, dst));
        else
            m_previewLabel->setText(QStringLiteral("预览：%1/* → %2/*").arg(dirName, dst));
    } else {
        m_previewLabel->setText(QStringLiteral("预览：%1 → %2")
                                    .arg(QFileInfo(src).fileName(), dep::resolveFileCopyTarget(src, dst)));
    }
}

void DeployConfigPage::addPlan()
{
    dep::DeployPlan p;
    p.id = QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
    p.name = QStringLiteral("部署方案 %1").arg(m_plans.size() + 1);
    p.stopOnError = true;
    p.autoBackup = true;
    m_plans.append(p);
    m_currentPlanIdx = m_plans.size() - 1;
    rebuildPlanTable();
    selectPlan(m_currentPlanIdx);
    persistAndNotify(QStringLiteral("已新建部署方案：%1").arg(p.name));
}

void DeployConfigPage::deletePlan()
{
    if (m_currentPlanIdx < 0 || m_currentPlanIdx >= m_plans.size())
        return;
    const QString removedName = m_plans.at(m_currentPlanIdx).name;
    m_plans.removeAt(m_currentPlanIdx);
    if (m_plans.isEmpty()) {
        dep::DeployPlan defPlan;
        defPlan.id = QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
        defPlan.name = QStringLiteral("默认平台部署方案");
        m_plans.append(defPlan);
    }
    m_currentPlanIdx = qBound(0, m_currentPlanIdx, m_plans.size() - 1);
    rebuildPlanTable();
    selectPlan(m_currentPlanIdx);
    persistAndNotify(QStringLiteral("已删除部署方案：%1").arg(removedName));
}

void DeployConfigPage::importPlan()
{
    const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("导入部署方案 JSON"),
                                                      QString(), QStringLiteral("JSON 方案 (*.json);;所有文件 (*)"));
    if (path.isEmpty())
        return;
    dep::DeployPlan imported;
    QString err;
    if (!dep::importPlanFromFile(path, &imported, &err)) {
        m_services.logError(err);
        m_services.showStatus(StatusState::Error, err);
        return;
    }
    m_plans.append(imported);
    m_currentPlanIdx = m_plans.size() - 1;
    rebuildPlanTable();
    selectPlan(m_currentPlanIdx);
    persistAndNotify(QStringLiteral("已导入部署方案：%1").arg(imported.name));
}

void DeployConfigPage::exportPlan()
{
    if (m_currentPlanIdx < 0 || m_currentPlanIdx >= m_plans.size())
        return;
    const dep::DeployPlan &p = m_plans.at(m_currentPlanIdx);
    const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("导出部署方案 JSON"),
                                                      p.name + QStringLiteral(".json"),
                                                      QStringLiteral("JSON 方案 (*.json);;所有文件 (*)"));
    if (path.isEmpty())
        return;
    QString err;
    if (!dep::exportPlanToFile(p, path, &err)) {
        m_services.logError(err);
        m_services.showStatus(StatusState::Error, err);
        return;
    }
    m_services.logSuccess(QStringLiteral("已导出部署方案到：%1").arg(path));
    m_services.showStatus(StatusState::Success, QStringLiteral("已导出部署方案 JSON"));
}

void DeployConfigPage::savePlanMeta()
{
    if (m_currentPlanIdx < 0 || m_currentPlanIdx >= m_plans.size())
        return;
    dep::DeployPlan &p = m_plans[m_currentPlanIdx];
    const QString name = m_planNameEdit->text().trimmed();
    if (!name.isEmpty())
        p.name = name;
    p.stopOnError = m_stopOnErrorCheck->isChecked();
    p.autoBackup = m_autoBackupCheck->isChecked();
    rebuildPlanTable();
    persistAndNotify(QStringLiteral("已保存方案配置：%1").arg(p.name));
}

void DeployConfigPage::addStep()
{
    if (m_currentPlanIdx < 0 || m_currentPlanIdx >= m_plans.size())
        return;
    dep::DeployPlan &p = m_plans[m_currentPlanIdx];
    dep::DeployStep s;
    s.id = QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
    s.type = p.steps.isEmpty() ? dep::StepType::ExtractArchive : dep::StepType::CopyDirectory;
    s.name = QStringLiteral("流程 %1 - %2").arg(p.steps.size() + 1).arg(dep::stepTypeName(s.type));
    s.enabled = true;
    s.overwrite = true;
    p.steps.append(s);
    m_currentStepIdx = p.steps.size() - 1;
    rebuildPlanTable();
    rebuildStepTable();
    loadStepIntoEditor(m_currentStepIdx);
    persistAndNotify(QStringLiteral("已新增流程 #%1，请在下方编辑后点击“保存流程”").arg(m_currentStepIdx + 1));
}

void DeployConfigPage::saveCurrentStep()
{
    if (m_currentPlanIdx < 0 || m_currentPlanIdx >= m_plans.size())
        return;
    dep::DeployPlan &p = m_plans[m_currentPlanIdx];
    if (m_currentStepIdx < 0 || m_currentStepIdx >= p.steps.size()) {
        addStep();
    }
    dep::DeployStep &s = p.steps[m_currentStepIdx];
    s.type = static_cast<dep::StepType>(m_stepTypeCombo->currentData().toInt());
    const QString name = m_stepNameEdit->text().trimmed();
    s.name = name.isEmpty() ? dep::stepTypeName(s.type) : name;
    s.enabled = m_stepEnabledCheck->isChecked();
    s.overwrite = m_stepOverwriteCheck->isChecked();
    s.sourcePath = m_srcEdit->text().trimmed();
    s.targetPath = m_dstEdit->text().trimmed();
    s.dirCopyMode = static_cast<dep::DirCopyMode>(m_dirModeCombo->currentData().toInt());
    s.note = m_noteEdit->text().trimmed();

    rebuildStepTable();
    persistAndNotify(QStringLiteral("已保存流程 #%1：%2").arg(m_currentStepIdx + 1).arg(s.name));
}

void DeployConfigPage::moveStep(int delta)
{
    if (m_currentPlanIdx < 0 || m_currentPlanIdx >= m_plans.size())
        return;
    dep::DeployPlan &p = m_plans[m_currentPlanIdx];
    const int target = m_currentStepIdx + delta;
    if (m_currentStepIdx < 0 || target < 0 || target >= p.steps.size())
        return;
    std::swap(p.steps[m_currentStepIdx], p.steps[target]);
    m_currentStepIdx = target;
    rebuildStepTable();
    loadStepIntoEditor(m_currentStepIdx);
    persistAndNotify(QStringLiteral("已调整流程顺序至 #%1").arg(m_currentStepIdx + 1));
}

void DeployConfigPage::deleteStep()
{
    if (m_currentPlanIdx < 0 || m_currentPlanIdx >= m_plans.size())
        return;
    dep::DeployPlan &p = m_plans[m_currentPlanIdx];
    if (m_currentStepIdx < 0 || m_currentStepIdx >= p.steps.size())
        return;
    const QString removed = p.steps.at(m_currentStepIdx).name;
    p.steps.removeAt(m_currentStepIdx);
    m_currentStepIdx = p.steps.isEmpty() ? -1 : qBound(0, m_currentStepIdx, p.steps.size() - 1);
    rebuildPlanTable();
    rebuildStepTable();
    loadStepIntoEditor(m_currentStepIdx);
    persistAndNotify(QStringLiteral("已删除流程：%1").arg(removed));
}

void DeployConfigPage::browseSource()
{
    const auto type = static_cast<dep::StepType>(m_stepTypeCombo->currentData().toInt());
    QString picked;
    if (type == dep::StepType::ExtractArchive) {
        picked = QFileDialog::getOpenFileName(
            this, QStringLiteral("选择安装包压缩文件"), m_srcEdit->text(),
            QStringLiteral("压缩包 (*.tar.gz *.tgz *.tar *.tar.bz2 *.tar.xz *.zip);;所有文件 (*)"));
    } else if (type == dep::StepType::CopyDirectory) {
        picked = QFileDialog::getExistingDirectory(this, QStringLiteral("选择源目录"), m_srcEdit->text());
    } else {
        picked = QFileDialog::getOpenFileName(this, QStringLiteral("选择源文件"), m_srcEdit->text());
    }
    if (!picked.isEmpty()) {
        m_srcEdit->setText(picked);
        if (type == dep::StepType::ExtractArchive && m_dstEdit->text().trimmed().isEmpty()) {
            const QFileInfo fi(picked);
            m_dstEdit->setText(fi.dir().filePath(fi.completeBaseName() + QStringLiteral("_extracted")));
        }
    }
}

void DeployConfigPage::browseTarget()
{
    const QString picked = QFileDialog::getExistingDirectory(
        this, QStringLiteral("选择目标目录"), m_dstEdit->text());
    if (!picked.isEmpty())
        m_dstEdit->setText(picked);
}

void DeployConfigPage::persistAndNotify(const QString &statusMsg)
{
    QString err;
    if (!dep::saveDeployPlans(m_services.dataDir(), m_plans, &err)) {
        m_services.logError(err);
        m_services.showStatus(StatusState::Error, err);
        return;
    }
    m_services.logInfo(statusMsg);
    m_services.showStatus(StatusState::Success, statusMsg);
    emit plansChanged(m_plans, m_currentPlanIdx);
}

} // namespace tw
