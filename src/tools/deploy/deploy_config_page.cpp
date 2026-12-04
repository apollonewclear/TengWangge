#include "tools/deploy/deploy_config_page.h"

#include "shell/frozen_views.h"
#include "shell/page_chrome.h"
#include "shell/theme.h"
#include "tools/deploy/archive_tree_dialog.h"
#include "tools/deploy/config_rules_dialog.h"
#include "tools/deploy/db_sql_dialog.h"

#include <QBrush>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QShortcut>
#include <QSplitter>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTreeWidget>
#include <QTreeWidgetItem>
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

QVariant encodePath(const QVector<int> &path)
{
    QStringList parts;
    parts.reserve(path.size());
    for (int idx : path)
        parts.append(QString::number(idx));
    return parts.join(QLatin1Char(','));
}

QVector<int> decodePath(const QVariant &v)
{
    QVector<int> out;
    const QString s = v.toString();
    if (s.isEmpty())
        return out;
    for (const QString &part : s.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        bool ok = false;
        const int idx = part.toInt(&ok);
        if (ok)
            out.append(idx);
    }
    return out;
}

} // namespace

DeployConfigPage::DeployConfigPage(const ToolServices &services, QWidget *parent)
    : QWidget(parent)
    , m_services(services)
    , m_runner(new TaskRunner(services, this))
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
    planBtnRow->addWidget(addPlanBtn, 1);
    planBtnRow->addWidget(delPlanBtn, 1);

    auto *sampleBtnRow = new QHBoxLayout;
    sampleBtnRow->setContentsMargins(0, 0, 0, 0);
    sampleBtnRow->setSpacing(4);
    QPushButton *sampleBtn = ui::makeActionButton(QStringLiteral("示例"), QStringLiteral("refresh"));
    sampleBtn->setToolTip(QStringLiteral("一键生成 3 大流程 / 4 子步骤的平台升级演示方案（含同名覆盖）"));
    m_revertSampleBtn = ui::makeActionButton(QStringLiteral("示例回退"), QStringLiteral("copy_left"));
    m_revertSampleBtn->setToolTip(QStringLiteral("移除演示方案与示例临时目录，恢复载入示例前的方案"));
    m_revertSampleBtn->setEnabled(false);
    sampleBtnRow->addWidget(sampleBtn, 1);
    sampleBtnRow->addWidget(m_revertSampleBtn, 1);

    leftLayout->addWidget(ui::makeLabel(QStringLiteral("部署方案列表"), "paneTitle"));
    leftLayout->addLayout(planBtnRow);
    leftLayout->addLayout(sampleBtnRow);

    m_planTable = new FrozenColumnTableWidget(1);
    m_planTable->setAccessibleName(QStringLiteral("部署方案列表"));
    ui::configureDataTable(m_planTable, {QStringLiteral("方案名称"), QStringLiteral("步骤")});
    m_planTable->setColumnWidth(0, 155);
    m_planTable->setColumnWidth(1, 52);
    m_planTable->syncFrozenColumns();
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

    // ---- 右侧：多层级树形流程编排 + 底部属性编辑卡片 ----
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
    m_planVarsBtn = ui::makeActionButton(QStringLiteral("环境变量 (0)"), QStringLiteral("info"));
    m_planVarsBtn->setToolTip(QStringLiteral("配置方案级共享环境变量（如 ${NODE_HOST}、${APP_PORT}），多配置文件联动一致"));
    m_dbProfilesBtn = ui::makeActionButton(QStringLiteral("数据源 (0)"), QStringLiteral("settings"));
    m_dbProfilesBtn->setToolTip(QStringLiteral("管理方案级数据库连接（达梦 DM8 disql / 人大金仓 ksql / Shell / SQLite）"));
    m_allConfigsBtn = ui::makeActionButton(QStringLiteral("配置总表"), QStringLiteral("export"));
    m_allConfigsBtn->setToolTip(QStringLiteral("在一张总表单中集中编辑当前方案全部「配置修改」步骤与规则，支持一键导入/导出总 CSV 与导出模板"));
    QPushButton *saveMetaBtn = ui::makeActionButton(QStringLiteral("保存方案"), QStringLiteral("save"));
    QLabel *planNameLbl = ui::makeLabel(QStringLiteral("方案名:"), "fieldLabel");
    planNameLbl->setWordWrap(false);
    metaRow->addWidget(planNameLbl);
    metaRow->addWidget(m_planNameEdit, 1);
    metaRow->addWidget(m_stopOnErrorCheck);
    metaRow->addWidget(m_autoBackupCheck);
    metaRow->addWidget(m_planVarsBtn);
    metaRow->addWidget(m_dbProfilesBtn);
    metaRow->addWidget(m_allConfigsBtn);
    metaRow->addWidget(saveMetaBtn);
    rightLayout->addLayout(metaRow);

    auto *stepToolRow = new QHBoxLayout;
    stepToolRow->setContentsMargins(0, 0, 0, 0);
    stepToolRow->setSpacing(5);
    QPushButton *addGroupBtn = ui::makeActionButton(QStringLiteral("新增大流程"), QStringLiteral("folder"));
    addGroupBtn->setToolTip(QStringLiteral("新增顶层大流程（流程组），可在其下编排多个子流程或嵌套子组"));
    QPushButton *addSubGroupBtn = new QPushButton(QStringLiteral("嵌套子组"));
    addSubGroupBtn->setToolTip(QStringLiteral("在当前流程组下新增子流程组（支持多层嵌套）"));
    QPushButton *addStepBtn = ui::makeActionButton(QStringLiteral("新增子流程"), QStringLiteral("add"));
    addStepBtn->setToolTip(QStringLiteral("在当前选中的大流程/流程组内新增执行子步骤（解压/目录拷贝/文件拷贝）"));
    QPushButton *upStepBtn = new QPushButton(QStringLiteral("上移"));
    QPushButton *downStepBtn = new QPushButton(QStringLiteral("下移"));
    QPushButton *copyStepBtn = new QPushButton(QStringLiteral("复制"));
    copyStepBtn->setToolTip(QStringLiteral("复制当前选中的大流程（含全部子流程）或子步骤 (Ctrl+C)"));
    m_pasteStepBtn = new QPushButton(QStringLiteral("粘贴"));
    m_pasteStepBtn->setToolTip(QStringLiteral("粘贴已复制的大流程或子步骤 (Ctrl+V)"));
    m_pasteStepBtn->setEnabled(false);
    QPushButton *delStepBtn = ui::makeActionButton(QStringLiteral("删除"), QStringLiteral("delete"));
    QLabel *treeTitle = ui::makeLabel(QStringLiteral("多级流程编排（大流程 → 子流程）"), "paneTitle");
    treeTitle->setWordWrap(false);
    stepToolRow->addWidget(treeTitle);
    stepToolRow->addStretch(1);
    stepToolRow->addWidget(addGroupBtn);
    stepToolRow->addWidget(addSubGroupBtn);
    stepToolRow->addWidget(addStepBtn);
    stepToolRow->addWidget(copyStepBtn);
    stepToolRow->addWidget(m_pasteStepBtn);
    stepToolRow->addWidget(upStepBtn);
    stepToolRow->addWidget(downStepBtn);
    stepToolRow->addWidget(delStepBtn);
    rightLayout->addLayout(stepToolRow);

    m_stepTree = new FrozenColumnTreeWidget(2);
    m_stepTree->setAccessibleName(QStringLiteral("多级部署流程编排树"));
    m_stepTree->setHeaderLabels({QStringLiteral("层级 / 流程名称"),
                                 QStringLiteral("启用"),
                                 QStringLiteral("类型"),
                                 QStringLiteral("源路径"),
                                 QStringLiteral("目标路径"),
                                 QStringLiteral("拷贝/覆写"),
                                 QStringLiteral("遇错策略")});
    m_stepTree->setAlternatingRowColors(true);
    m_stepTree->setUniformRowHeights(true);
    m_stepTree->setIndentation(18);
    m_stepTree->setColumnWidth(0, 235);
    m_stepTree->setColumnWidth(1, 50);
    m_stepTree->setColumnWidth(2, 76);
    m_stepTree->setColumnWidth(3, 240);
    m_stepTree->setColumnWidth(4, 240);
    m_stepTree->setColumnWidth(5, 108);
    m_stepTree->setColumnWidth(6, 86);
    m_stepTree->syncFrozenColumns();
    rightLayout->addWidget(m_stepTree, 1);

    // ---- 底部步骤/流程组属性配置卡片 ----
    QFrame *editorCard = ui::makeCard();
    auto *grid = new QGridLayout(editorCard);
    grid->setContentsMargins(10, 8, 10, 8);
    grid->setHorizontalSpacing(8);
    grid->setVerticalSpacing(6);

    auto makeFieldLbl = [](const QString &text) {
        QLabel *l = ui::makeLabel(text, "fieldLabel");
        l->setWordWrap(false);
        return l;
    };

    m_stepTypeCombo = new QComboBox;
    m_stepTypeCombo->addItem(QStringLiteral("流程组（大流程）"), static_cast<int>(dep::StepType::Group));
    m_stepTypeCombo->addItem(QStringLiteral("解压缩"), static_cast<int>(dep::StepType::ExtractArchive));
    m_stepTypeCombo->addItem(QStringLiteral("目录拷贝"), static_cast<int>(dep::StepType::CopyDirectory));
    m_stepTypeCombo->addItem(QStringLiteral("目录迁移 (mv)"), static_cast<int>(dep::StepType::MoveDirectory));
    m_stepTypeCombo->addItem(QStringLiteral("新建目录 (mkdir)"), static_cast<int>(dep::StepType::CreateDirectory));
    m_stepTypeCombo->addItem(QStringLiteral("配置修改"), static_cast<int>(dep::StepType::ModifyConfig));
    m_stepTypeCombo->addItem(QStringLiteral("数据库 / SQL脚本"), static_cast<int>(dep::StepType::ExecuteSql));
    m_stepTypeCombo->addItem(QStringLiteral("文件拷贝"), static_cast<int>(dep::StepType::CopyFile));

    m_stepNameEdit = new QLineEdit;
    m_stepNameEdit->setPlaceholderText(QStringLiteral("例如：大流程1：安装包解压 / 拷贝 dirA 到 var"));
    m_stepEnabledCheck = new QCheckBox(QStringLiteral("启用"));
    m_stepEnabledCheck->setChecked(true);
    m_stepOverwriteCheck = new QCheckBox(QStringLiteral("允许覆盖"));
    m_stepOverwriteCheck->setChecked(true);
    m_errorPolicyLabel = makeFieldLbl(QStringLiteral("遇错:"));
    m_errorPolicyCombo = new QComboBox;
    m_errorPolicyCombo->addItem(QStringLiteral("遇错终止"), static_cast<int>(dep::StepErrorPolicy::StopOnError));
    m_errorPolicyCombo->addItem(QStringLiteral("遇错跳过"), static_cast<int>(dep::StepErrorPolicy::SkipOnError));
    m_errorPolicyCombo->setToolTip(QStringLiteral("设置该步骤执行失败时的处理方式：终止整个部署或跳过并继续后续步骤"));

    m_srcLabel = makeFieldLbl(QStringLiteral("压缩包路径:"));
    m_srcEdit = new QLineEdit;
    m_srcEdit->setPlaceholderText(QStringLiteral("选择或输入路径，支持 ${EXTRACT_DIR} 引用上一步解压目录"));
    m_browseSrcBtn = ui::makeActionButton(QStringLiteral("浏览"), QStringLiteral("folder"));
    m_inspectArchiveBtn = ui::makeActionButton(QStringLiteral("预检包内容"), QStringLiteral("info"));
    m_inspectArchiveBtn->setToolTip(QStringLiteral("树形浏览压缩包内全部目录与文件，支持大包关键字检索（不执行实际解压）"));
    m_extractNowBtn = ui::makeActionButton(QStringLiteral("解压"), QStringLiteral("play"));
    m_extractNowBtn->setToolTip(QStringLiteral("立即解压到目标目录，方便后续拷贝步骤直接浏览已解压的本地目录"));
    m_cleanExtractBtn = ui::makeActionButton(QStringLiteral("删除解压"), QStringLiteral("delete"));
    m_cleanExtractBtn->setToolTip(QStringLiteral("安全删除当前解压目标目录（自动拦截根目录与系统目录）"));
    m_insertVarBtn = ui::makeActionButton(QStringLiteral("从解压选择"), QStringLiteral("search"));
    m_insertVarBtn->setToolTip(QStringLiteral("打开可搜索目录树，从前置“解压缩”步骤中直接点选源目录或文件"));

    m_dstLabel = makeFieldLbl(QStringLiteral("解压目标目录:"));
    m_dstEdit = new QLineEdit;
    m_dstEdit->setPlaceholderText(QStringLiteral("输入或选择目标路径，例如 /home/nusp/var/"));
    m_browseDstBtn = ui::makeActionButton(QStringLiteral("浏览"), QStringLiteral("folder"));

    m_dirModeLabel = makeFieldLbl(QStringLiteral("拷贝方式:"));
    m_dirModeCombo = new QComboBox;
    m_dirModeCombo->addItem(QStringLiteral("连同源目录名一起拷贝"), static_cast<int>(dep::DirCopyMode::IncludeSelf));
    m_dirModeCombo->addItem(QStringLiteral("合并目录内容到目标"), static_cast<int>(dep::DirCopyMode::MergeContents));

    m_editRulesBtn = ui::makeActionButton(QStringLiteral("编辑修改规则 (0条)"), QStringLiteral("add"));
    m_editRulesBtn->setToolTip(QStringLiteral("打开结构化配置修改规则清单表，支持从原文件读取键、插入共享变量与 CSV 导入导出"));
    m_previewDiffBtn = ui::makeActionButton(QStringLiteral("预览 Diff"), QStringLiteral("compare"));
    m_previewDiffBtn->setToolTip(QStringLiteral("内存中推演修改前/修改后差异，不修改磁盘文件"));
    m_cfgEncodingLabel = makeFieldLbl(QStringLiteral("编码:"));
    m_cfgEncodingCombo = new QComboBox;
    m_cfgEncodingCombo->addItem(QStringLiteral("自动(保原编码)"), QString());
    m_cfgEncodingCombo->addItem(QStringLiteral("UTF-8"), QStringLiteral("UTF-8"));
    m_cfgEncodingCombo->addItem(QStringLiteral("UTF-8 BOM"), QStringLiteral("UTF-8-BOM"));
    m_cfgEncodingCombo->addItem(QStringLiteral("GB18030 / GBK"), QStringLiteral("GB18030"));
    m_cfgEncodingCombo->addItem(QStringLiteral("ISO-8859-1"), QStringLiteral("ISO-8859-1"));
    m_cfgEncodingCombo->setToolTip(QStringLiteral("指定目标配置文件读写编码；默认自动识别并保持原文件编码与 BOM"));

    m_dbProfileLabel = makeFieldLbl(QStringLiteral("数据源:"));
    m_dbProfileCombo = new QComboBox;
    m_dbProfileCombo->setMinimumWidth(200);
    m_editSqlScriptsBtn = ui::makeActionButton(QStringLiteral("编排 SQL/Shell 脚本 (0个)"), QStringLiteral("add"));
    m_editSqlScriptsBtn->setToolTip(QStringLiteral("添加单个或多个 .sql / .sh（含 disql 包装脚本），支持目录扫描自然排序、高危检测与回退断言"));

    m_runAsUserLabel = makeFieldLbl(QStringLiteral("执行用户:"));
    m_runAsUserCombo = new QComboBox;
    m_runAsUserCombo->setEditable(true);
    m_runAsUserCombo->setMinimumWidth(135);
    const QString curUser = dep::currentSystemUser();
    m_runAsUserCombo->addItem(QStringLiteral("当前用户 (%1)").arg(curUser), QString());
    m_runAsUserCombo->addItem(QStringLiteral("root"), QStringLiteral("root"));
    m_runAsUserCombo->setToolTip(QStringLiteral("默认使用当前用户（免密）；可选择 root 或手动输入其他系统用户名"));

    m_runAsPwdLabel = makeFieldLbl(QStringLiteral("用户密码:"));
    m_runAsPwdEdit = new QLineEdit;
    m_runAsPwdEdit->setEchoMode(QLineEdit::Password);
    m_runAsPwdEdit->setPlaceholderText(QStringLiteral("当前用户无需密码；其他用户在此输入（仅内存保存）"));
    m_runAsPwdEdit->setEnabled(false);

    m_noteEdit = new QLineEdit;
    m_noteEdit->setPlaceholderText(QStringLiteral("可选备注（如阶段说明、覆盖策略）"));
    m_previewLabel = ui::makeLabel(QStringLiteral("路径预览：—"), "code");
    m_previewLabel->setWordWrap(false);
    m_previewLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_previewLabel->setMinimumWidth(0);
    QPushButton *saveStepBtn = ui::makeActionButton(QStringLiteral("保存节点"), QStringLiteral("save"));

    grid->addWidget(makeFieldLbl(QStringLiteral("节点类型:")), 0, 0);
    grid->addWidget(m_stepTypeCombo, 0, 1);
    grid->addWidget(makeFieldLbl(QStringLiteral("流程名称:")), 0, 2);
    grid->addWidget(m_stepNameEdit, 0, 3, 1, 2);
    auto *flagBox = new QHBoxLayout;
    flagBox->setContentsMargins(0, 0, 0, 0);
    flagBox->setSpacing(6);
    flagBox->addWidget(m_stepEnabledCheck);
    flagBox->addWidget(m_stepOverwriteCheck);
    flagBox->addWidget(m_errorPolicyLabel);
    flagBox->addWidget(m_errorPolicyCombo);
    grid->addLayout(flagBox, 0, 5);

    grid->addWidget(m_srcLabel, 1, 0);
    grid->addWidget(m_srcEdit, 1, 1, 1, 3);
    grid->addWidget(m_browseSrcBtn, 1, 4);
    auto *srcExtraBox = new QHBoxLayout;
    srcExtraBox->setContentsMargins(0, 0, 0, 0);
    srcExtraBox->setSpacing(4);
    srcExtraBox->addWidget(m_inspectArchiveBtn);
    srcExtraBox->addWidget(m_extractNowBtn);
    srcExtraBox->addWidget(m_cleanExtractBtn);
    srcExtraBox->addWidget(m_insertVarBtn);
    grid->addLayout(srcExtraBox, 1, 5);

    grid->addWidget(m_dstLabel, 2, 0);
    grid->addWidget(m_dstEdit, 2, 1, 1, 3);
    grid->addWidget(m_browseDstBtn, 2, 4);
    auto *modeBox = new QHBoxLayout;
    modeBox->setContentsMargins(0, 0, 0, 0);
    modeBox->setSpacing(4);
    modeBox->addWidget(m_dirModeLabel);
    modeBox->addWidget(m_dirModeCombo, 1);
    modeBox->addWidget(m_editRulesBtn);
    modeBox->addWidget(m_previewDiffBtn);
    modeBox->addWidget(m_cfgEncodingLabel);
    modeBox->addWidget(m_cfgEncodingCombo);
    modeBox->addWidget(m_dbProfileLabel);
    modeBox->addWidget(m_dbProfileCombo, 1);
    modeBox->addWidget(m_editSqlScriptsBtn);
    grid->addLayout(modeBox, 2, 5);

    grid->addWidget(m_runAsUserLabel, 3, 0);
    grid->addWidget(m_runAsUserCombo, 3, 1);
    grid->addWidget(m_runAsPwdLabel, 3, 2);
    grid->addWidget(m_runAsPwdEdit, 3, 3, 1, 3);

    grid->addWidget(makeFieldLbl(QStringLiteral("备注:")), 4, 0);
    grid->addWidget(m_noteEdit, 4, 1, 1, 2);
    grid->addWidget(m_previewLabel, 4, 3, 1, 2);
    grid->addWidget(saveStepBtn, 4, 5);
    grid->setColumnStretch(3, 1);
    rightLayout->addWidget(editorCard);

    splitter->addWidget(leftPane);
    splitter->addWidget(rightPane);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({225, 905});
    root->addWidget(splitter, 1);

    // ---- 信号连接 ----
    connect(addPlanBtn, &QPushButton::clicked, this, &DeployConfigPage::addPlan);
    connect(delPlanBtn, &QPushButton::clicked, this, &DeployConfigPage::deletePlan);
    connect(sampleBtn, &QPushButton::clicked, this, [this]() { loadSamplePlan(); });
    connect(m_revertSampleBtn, &QPushButton::clicked, this, [this]() { revertSamplePlan(); });
    connect(importBtn, &QPushButton::clicked, this, &DeployConfigPage::importPlan);
    connect(exportBtn, &QPushButton::clicked, this, &DeployConfigPage::exportPlan);
    connect(m_planVarsBtn, &QPushButton::clicked, this, &DeployConfigPage::editPlanVariables);
    connect(saveMetaBtn, &QPushButton::clicked, this, &DeployConfigPage::savePlanMeta);
    connect(m_editRulesBtn, &QPushButton::clicked, this, &DeployConfigPage::editConfigRules);
    connect(m_previewDiffBtn, &QPushButton::clicked, this, &DeployConfigPage::previewConfigDiff);
    connect(m_dbProfilesBtn, &QPushButton::clicked, this, &DeployConfigPage::editDbProfiles);
    connect(m_allConfigsBtn, &QPushButton::clicked, this, &DeployConfigPage::editAllConfigsSheet);
    connect(m_editSqlScriptsBtn, &QPushButton::clicked, this, &DeployConfigPage::editSqlScripts);
    connect(m_dbProfileCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        updatePreviewLabel();
    });

    connect(addGroupBtn, &QPushButton::clicked, this, &DeployConfigPage::addTopGroup);
    connect(addSubGroupBtn, &QPushButton::clicked, this, &DeployConfigPage::addChildGroup);
    connect(addStepBtn, &QPushButton::clicked, this, &DeployConfigPage::addChildStep);
    connect(upStepBtn, &QPushButton::clicked, this, [this]() { moveStep(-1); });
    connect(downStepBtn, &QPushButton::clicked, this, [this]() { moveStep(1); });
    connect(copyStepBtn, &QPushButton::clicked, this, [this]() { copySelectedStep(); });
    connect(m_pasteStepBtn, &QPushButton::clicked, this, [this]() { pasteStep(); });
    connect(delStepBtn, &QPushButton::clicked, this, &DeployConfigPage::deleteStep);
    auto *copySc = new QShortcut(QKeySequence::Copy, m_stepTree);
    copySc->setContext(Qt::WidgetWithChildrenShortcut);
    connect(copySc, &QShortcut::activated, this, [this]() { copySelectedStep(); });
    auto *pasteSc = new QShortcut(QKeySequence::Paste, m_stepTree);
    pasteSc->setContext(Qt::WidgetWithChildrenShortcut);
    connect(pasteSc, &QShortcut::activated, this, [this]() { pasteStep(); });
    connect(m_runAsUserCombo, &QComboBox::currentTextChanged, this, [this](const QString &) {
        updateRunAsPasswordState();
        updatePreviewLabel();
    });
    connect(saveStepBtn, &QPushButton::clicked, this, &DeployConfigPage::saveCurrentStep);
    connect(m_browseSrcBtn, &QPushButton::clicked, this, &DeployConfigPage::browseSource);
    connect(m_browseDstBtn, &QPushButton::clicked, this, &DeployConfigPage::browseTarget);
    connect(m_inspectArchiveBtn, &QPushButton::clicked, this, &DeployConfigPage::openArchivePreviewDialog);
    connect(m_extractNowBtn, &QPushButton::clicked, this, &DeployConfigPage::extractCurrentArchiveNow);
    connect(m_cleanExtractBtn, &QPushButton::clicked, this, &DeployConfigPage::cleanCurrentExtractDir);
    connect(m_insertVarBtn, &QPushButton::clicked, this, &DeployConfigPage::showExtractedSourceDialog);

    connect(m_runner, &TaskRunner::finished, this, [this](bool success, bool canceled, const QString &err) {
        const AsyncTaskKind kind = m_taskKind;
        m_taskKind = AsyncTaskKind::None;
        setAsyncButtonsEnabled(true);
        if (canceled)
            return;

        if (!success) {
            if (!err.isEmpty()) {
                m_services.logError(err);
                m_services.showStatus(StatusState::Error, err);
            }
            return;
        }

        if (kind == AsyncTaskKind::Extract) {
            const QString msg = QStringLiteral("解压完成：后续拷贝步骤可直接点击“浏览”选择已解压目录");
            m_services.logSuccess(msg);
            m_services.showStatus(StatusState::Success, msg);
        } else if (kind == AsyncTaskKind::Clean) {
            QString cleaned;
            {
                QMutexLocker lock(&m_asyncMutex);
                cleaned = m_pendingCleanDir;
            }
            const QString okMsg = QStringLiteral("已清理删除解压目录：%1").arg(cleaned);
            m_services.logSuccess(okMsg);
            m_services.showStatus(StatusState::Success, okMsg);
        } else if (kind == AsyncTaskKind::InspectPreview) {
            QString path;
            QString dst;
            dep::ArchiveInspectResult res;
            {
                QMutexLocker lock(&m_asyncMutex);
                path = m_pendingPreviewPath;
                dst = m_pendingPreviewDst;
                res = m_pendingPreviewRes;
            }
            m_cachedInspectPath = path;
            m_cachedInspect = res;
            updatePreviewLabel();
            if (res.ok) {
                m_services.showStatus(
                    StatusState::Success,
                    QStringLiteral("压缩包预检成功：共 %1 个文件，%2 个目录（顶层目录：%3）")
                        .arg(res.fileCount)
                        .arg(res.allSubDirs.size())
                        .arg(res.topLevelDirs.isEmpty()
                                 ? QStringLiteral("无")
                                 : res.topLevelDirs.join(QStringLiteral(", "))));
                ArchiveTreeDialog::Source src;
                src.label = QFileInfo(path).fileName();
                src.baseExpr = dst;
                src.archivePath = path;
                src.inspect = res;
                ArchiveTreeDialog dlg(ArchiveTreeDialog::Mode::PreviewOnly, {src}, this);
                dlg.exec();
            } else {
                m_services.showStatus(StatusState::Error, res.error);
            }
        } else if (kind == AsyncTaskKind::InspectPick) {
            ArchiveTreeDialog::Mode mode = ArchiveTreeDialog::Mode::PickDirectory;
            QVector<ArchiveTreeDialog::Source> sources;
            {
                QMutexLocker lock(&m_asyncMutex);
                mode = m_pendingPickMode;
                sources = m_pendingPickSources;
            }
            ArchiveTreeDialog dlg(mode, sources, this);
            if (dlg.exec() == QDialog::Accepted && !dlg.selectedPathExpression().isEmpty()) {
                m_srcEdit->setText(dlg.selectedPathExpression());
                m_srcEdit->setFocus();
            }
        }
    });

    connect(m_planTable, &QTableWidget::currentCellChanged, this, [this](int row, int, int, int) {
        if (!m_loadingUi && row >= 0)
            selectPlan(row);
    });
    connect(m_stepTree, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *cur, QTreeWidgetItem *) {
        if (!m_loadingUi && cur)
            loadStepIntoEditor(pathFromItem(cur));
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

dep::DeployStep *DeployConfigPage::stepAtPath(const QVector<int> &path)
{
    if (m_currentPlanIdx < 0 || m_currentPlanIdx >= m_plans.size() || path.isEmpty())
        return nullptr;
    QVector<dep::DeployStep> *vec = &m_plans[m_currentPlanIdx].steps;
    dep::DeployStep *cur = nullptr;
    for (int i = 0; i < path.size(); ++i) {
        const int idx = path.at(i);
        if (idx < 0 || idx >= vec->size())
            return nullptr;
        cur = &(*vec)[idx];
        vec = &cur->children;
    }
    return cur;
}

QVector<dep::DeployStep> *DeployConfigPage::parentVectorAtPath(const QVector<int> &path, int *outIndex)
{
    if (m_currentPlanIdx < 0 || m_currentPlanIdx >= m_plans.size() || path.isEmpty())
        return nullptr;
    QVector<dep::DeployStep> *vec = &m_plans[m_currentPlanIdx].steps;
    for (int i = 0; i < path.size() - 1; ++i) {
        const int idx = path.at(i);
        if (idx < 0 || idx >= vec->size())
            return nullptr;
        vec = &(*vec)[idx].children;
    }
    const int lastIdx = path.last();
    if (lastIdx < 0 || lastIdx >= vec->size())
        return nullptr;
    if (outIndex)
        *outIndex = lastIdx;
    return vec;
}

QVector<int> DeployConfigPage::pathFromItem(const QTreeWidgetItem *item) const
{
    return item ? decodePath(item->data(0, Qt::UserRole)) : QVector<int>{};
}

QTreeWidgetItem *DeployConfigPage::findItemByPath(const QVector<int> &path) const
{
    if (path.isEmpty())
        return nullptr;
    QTreeWidgetItem *cur = m_stepTree->topLevelItem(path.at(0));
    for (int i = 1; i < path.size() && cur; ++i)
        cur = cur->child(path.at(i));
    return cur;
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
    if (!m_sampleLoaded && m_currentPlanIdx >= 0 && m_currentPlanIdx < m_plans.size()
        && m_plans.at(m_currentPlanIdx).id != QLatin1String("sample-plan")) {
        m_preSamplePlanId = m_plans.at(m_currentPlanIdx).id;
    }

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

    m_sampleLoaded = true;
    if (m_revertSampleBtn)
        m_revertSampleBtn->setEnabled(true);
    rebuildPlanTable();
    selectPlan(m_currentPlanIdx);
    persistAndNotify(QStringLiteral("已载入 5 大流程 / 7 子步骤的平台升级演示方案（含共享变量一致性校验与 SQL 脚本升级）"));
    return true;
}

bool DeployConfigPage::revertSamplePlan()
{
    int sampleIdx = -1;
    for (int i = 0; i < m_plans.size(); ++i) {
        if (m_plans.at(i).id == QLatin1String("sample-plan")) {
            sampleIdx = i;
            break;
        }
    }
    if (sampleIdx >= 0)
        m_plans.removeAt(sampleIdx);

    if (!m_services.dataDir().isEmpty()) {
        const QString sampleDir = QDir(m_services.dataDir()).filePath(QStringLiteral("sample_deploy"));
        if (QDir(sampleDir).exists())
            QDir(sampleDir).removeRecursively();
    }

    if (m_plans.isEmpty()) {
        dep::DeployPlan p;
        p.id = QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
        p.name = QStringLiteral("默认平台部署方案");
        p.stopOnError = true;
        p.autoBackup = true;
        m_plans.append(p);
    }

    int restoreIdx = 0;
    if (!m_preSamplePlanId.isEmpty()) {
        for (int i = 0; i < m_plans.size(); ++i) {
            if (m_plans.at(i).id == m_preSamplePlanId) {
                restoreIdx = i;
                break;
            }
        }
    }
    m_preSamplePlanId.clear();
    m_sampleLoaded = false;
    if (m_revertSampleBtn)
        m_revertSampleBtn->setEnabled(false);

    rebuildPlanTable();
    selectPlan(restoreIdx);
    persistAndNotify(QStringLiteral("已回退演示方案并清理示例临时目录"));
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
        m_planTable->setItem(i, 1, makeCell(QString::number(dep::countPlanLeafSteps(p)), Qt::AlignCenter));
    }
    if (m_currentPlanIdx >= 0 && m_currentPlanIdx < m_planTable->rowCount())
        m_planTable->selectRow(m_currentPlanIdx);
    m_loadingUi = false;
}

void DeployConfigPage::selectPlan(int planIndex)
{
    if (planIndex < 0 || planIndex >= m_plans.size()) {
        m_currentPlanIdx = -1;
        m_currentStepPath.clear();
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

    m_currentStepPath = p.steps.isEmpty() ? QVector<int>{} : QVector<int>{0};
    updatePlanVarsButtonText();
    updateDbProfilesButtonText();
    updateAllConfigsButtonText();
    rebuildDbProfileCombo();
    rebuildStepTree();
    loadStepIntoEditor(m_currentStepPath);
    emit plansChanged(m_plans, m_currentPlanIdx);
}

void DeployConfigPage::populateTreeNodes(QTreeWidgetItem *parentItem,
                                         const QVector<dep::DeployStep> &nodes,
                                         const QVector<int> &parentPath,
                                         const QString &prefixNo)
{
    const Theme &theme = Theme::workbench();
    for (int i = 0; i < nodes.size(); ++i) {
        const dep::DeployStep &s = nodes.at(i);
        QVector<int> myPath = parentPath;
        myPath.append(i);
        const QString myNo = prefixNo.isEmpty()
            ? QString::number(i + 1)
            : QStringLiteral("%1.%2").arg(prefixNo).arg(i + 1);

        auto *item = parentItem ? new QTreeWidgetItem(parentItem) : new QTreeWidgetItem(m_stepTree);
        item->setData(0, Qt::UserRole, encodePath(myPath));
        item->setText(0, QStringLiteral("[%1] %2").arg(myNo, s.name));
        item->setText(1, s.enabled ? QStringLiteral("启用") : QStringLiteral("禁用"));
        item->setTextAlignment(1, Qt::AlignCenter);
        item->setForeground(1, QBrush(s.enabled ? theme.statusSuccess : theme.disabledText));

        item->setText(2, dep::stepTypeName(s.type));
        item->setTextAlignment(2, Qt::AlignCenter);
        item->setForeground(2, QBrush(s.isGroup() ? theme.accent : theme.primary));

        if (s.isGroup()) {
            QFont boldF = item->font(0);
            boldF.setBold(true);
            item->setFont(0, boldF);
            item->setForeground(0, QBrush(theme.primary));
            item->setText(3, s.note.isEmpty() ? QStringLiteral("（流程组容器）") : s.note);
            item->setText(4, QStringLiteral("含 %1 个可执行步骤").arg(s.leafCount()));
            item->setText(5, QStringLiteral("大流程"));
            item->setTextAlignment(5, Qt::AlignCenter);
            item->setText(6, QStringLiteral("—"));
            item->setTextAlignment(6, Qt::AlignCenter);
            populateTreeNodes(item, s.children, myPath, myNo);
        } else {
            const bool noSource = (s.type == dep::StepType::CreateDirectory
                                   || s.type == dep::StepType::ModifyConfig
                                   || s.type == dep::StepType::ExecuteSql);
            item->setText(3, noSource ? QStringLiteral("—") : s.sourcePath);
            item->setToolTip(3, noSource ? QString() : s.sourcePath);
            if (s.type == dep::StepType::ExecuteSql) {
                QString dbLabel = QStringLiteral("（未关联数据源）");
                if (m_currentPlanIdx >= 0 && m_currentPlanIdx < m_plans.size()) {
                    for (const dep::DbConnectionProfile &dp : m_plans.at(m_currentPlanIdx).dbProfiles) {
                        if (dp.id == s.dbProfileId) {
                            dbLabel = QStringLiteral("[%1] %2").arg(dep::dbEngineName(dp.engine), dp.name);
                            break;
                        }
                    }
                }
                item->setText(4, dbLabel);
                item->setToolTip(4, dbLabel);
            } else {
                item->setText(4, s.targetPath);
                item->setToolTip(4, s.targetPath);
            }
            QString policy;
            if (s.type == dep::StepType::CopyDirectory)
                policy = dep::dirCopyModeName(s.dirCopyMode);
            else if (s.type == dep::StepType::MoveDirectory)
                policy = QStringLiteral("mv·%1").arg(dep::dirCopyModeName(s.dirCopyMode));
            else if (s.type == dep::StepType::CreateDirectory)
                policy = QStringLiteral("递归创建");
            else if (s.type == dep::StepType::ModifyConfig)
                policy = QStringLiteral("修改 %1 条规则").arg(s.configRules.size());
            else if (s.type == dep::StepType::ExecuteSql)
                policy = QStringLiteral("执行 %1 个脚本").arg(s.sqlScripts.size());
            else if (s.type == dep::StepType::CopyFile)
                policy = s.overwrite ? QStringLiteral("覆盖写入") : QStringLiteral("跳过已有");
            else
                policy = QStringLiteral("安全解压");
            if (!dep::isCurrentSystemUser(s.runAsUser))
                policy = QStringLiteral("[%1] %2").arg(s.runAsUser.trimmed(), policy);
            item->setText(5, policy);
            item->setTextAlignment(5, Qt::AlignCenter);
            item->setText(6, dep::errorPolicyName(s.errorPolicy));
            item->setTextAlignment(6, Qt::AlignCenter);
            item->setForeground(6, QBrush(s.errorPolicy == dep::StepErrorPolicy::SkipOnError
                                              ? theme.accent
                                              : theme.textMuted));
        }
    }
}

void DeployConfigPage::rebuildStepTree()
{
    m_loadingUi = true;
    m_stepTree->clear();
    if (m_currentPlanIdx >= 0 && m_currentPlanIdx < m_plans.size()) {
        populateTreeNodes(nullptr, m_plans.at(m_currentPlanIdx).steps, {}, QString());
        m_stepTree->expandAllSynced();
        if (QTreeWidgetItem *sel = findItemByPath(m_currentStepPath))
            m_stepTree->setCurrentItem(sel);
    }
    m_loadingUi = false;
}

void DeployConfigPage::loadStepIntoEditor(const QVector<int> &path)
{
    m_currentStepPath = path;
    dep::DeployStep *s = stepAtPath(path);
    if (!s) {
        m_stepNameEdit->clear();
        m_srcEdit->clear();
        m_dstEdit->clear();
        m_noteEdit->clear();
        m_editingConfigRules.clear();
        m_editingSqlScripts.clear();
        m_editingSqlExpandVars = false;
        m_editingSqlStopOnError = true;
        m_editingSqlRollback.clear();
        m_editingSqlVerifyQuery.clear();
        m_editingSqlVerifyExpected.clear();
        m_editingShellArgs.clear();
        updateConfigRulesButtonText();
        updateSqlScriptsButtonText();
        updateEditorVisibility();
        updatePreviewLabel();
        return;
    }

    m_loadingUi = true;
    const int tIdx = m_stepTypeCombo->findData(static_cast<int>(s->type));
    if (tIdx >= 0)
        m_stepTypeCombo->setCurrentIndex(tIdx);
    m_stepNameEdit->setText(s->name);
    m_stepEnabledCheck->setChecked(s->enabled);
    m_stepOverwriteCheck->setChecked(s->overwrite);
    m_srcEdit->setText(s->sourcePath);
    m_dstEdit->setText(s->targetPath);
    const int mIdx = m_dirModeCombo->findData(static_cast<int>(s->dirCopyMode));
    if (mIdx >= 0)
        m_dirModeCombo->setCurrentIndex(mIdx);
    const int epIdx = m_errorPolicyCombo->findData(static_cast<int>(s->errorPolicy));
    if (epIdx >= 0)
        m_errorPolicyCombo->setCurrentIndex(epIdx);
    if (dep::isCurrentSystemUser(s->runAsUser)) {
        m_runAsUserCombo->setCurrentIndex(0);
    } else {
        const int uIdx = m_runAsUserCombo->findText(s->runAsUser.trimmed());
        if (uIdx >= 0)
            m_runAsUserCombo->setCurrentIndex(uIdx);
        else
            m_runAsUserCombo->setEditText(s->runAsUser.trimmed());
    }
    m_runAsPwdEdit->setText(s->runAsPassword);
    m_noteEdit->setText(s->note);
    m_editingConfigRules = s->configRules;
    const int encIdx = m_cfgEncodingCombo->findData(s->configEncoding.trimmed());
    m_cfgEncodingCombo->setCurrentIndex(encIdx >= 0 ? encIdx : 0);
    m_editingSqlScripts = s->sqlScripts;
    m_editingSqlExpandVars = s->sqlExpandVars;
    m_editingSqlStopOnError = s->sqlStopOnError;
    m_editingSqlRollback = s->sqlRollbackScript;
    m_editingSqlVerifyQuery = s->sqlVerifyQuery;
    m_editingSqlVerifyExpected = s->sqlVerifyExpected;
    m_editingShellArgs = s->shellArgs;
    const int dbIdx = m_dbProfileCombo->findData(s->dbProfileId);
    if (dbIdx >= 0)
        m_dbProfileCombo->setCurrentIndex(dbIdx);
    updateConfigRulesButtonText();
    updateSqlScriptsButtonText();
    if (QTreeWidgetItem *sel = findItemByPath(path))
        m_stepTree->setCurrentItem(sel);
    m_loadingUi = false;

    updateEditorVisibility();
    updateRunAsPasswordState();
    if (s->type == dep::StepType::ExtractArchive) {
        inspectCurrentArchiveFromCache();
    } else {
        updatePreviewLabel();
    }
}

void DeployConfigPage::updateEditorVisibility()
{
    const auto type = static_cast<dep::StepType>(m_stepTypeCombo->currentData().toInt());
    const bool isGrp = (type == dep::StepType::Group);
    const bool isMkdir = (type == dep::StepType::CreateDirectory);
    const bool isModifyCfg = (type == dep::StepType::ModifyConfig);
    const bool isExecSql = (type == dep::StepType::ExecuteSql);

    m_stepOverwriteCheck->setVisible(!isGrp && !isMkdir && !isModifyCfg && !isExecSql);
    m_errorPolicyLabel->setVisible(!isGrp);
    m_errorPolicyCombo->setVisible(!isGrp);
    m_srcLabel->setVisible(!isGrp && !isMkdir && !isModifyCfg && !isExecSql);
    m_srcEdit->setVisible(!isGrp && !isMkdir && !isModifyCfg && !isExecSql);
    m_browseSrcBtn->setVisible(!isGrp && !isMkdir && !isModifyCfg && !isExecSql);
    m_dstLabel->setVisible(!isGrp && !isExecSql);
    m_dstEdit->setVisible(!isGrp && !isExecSql);
    m_browseDstBtn->setVisible(!isGrp && !isExecSql);
    m_editRulesBtn->setVisible(isModifyCfg);
    m_previewDiffBtn->setVisible(isModifyCfg);
    m_cfgEncodingLabel->setVisible(isModifyCfg);
    m_cfgEncodingCombo->setVisible(isModifyCfg);
    m_dbProfileLabel->setVisible(isExecSql);
    m_dbProfileCombo->setVisible(isExecSql);
    m_editSqlScriptsBtn->setVisible(isExecSql);

    const bool supportsRunAs = (type == dep::StepType::CopyDirectory
                                || type == dep::StepType::MoveDirectory
                                || type == dep::StepType::CreateDirectory
                                || type == dep::StepType::CopyFile
                                || type == dep::StepType::ModifyConfig
                                || type == dep::StepType::ExecuteSql);
    m_runAsUserLabel->setVisible(supportsRunAs);
    m_runAsUserCombo->setVisible(supportsRunAs);
    m_runAsPwdLabel->setVisible(supportsRunAs);
    m_runAsPwdEdit->setVisible(supportsRunAs);

    if (isGrp || isMkdir || isModifyCfg || isExecSql) {
        if (isMkdir)
            m_dstLabel->setText(QStringLiteral("新建目录路径:"));
        else if (isModifyCfg)
            m_dstLabel->setText(QStringLiteral("目标配置文件:"));
        m_inspectArchiveBtn->setVisible(false);
        m_extractNowBtn->setVisible(false);
        m_cleanExtractBtn->setVisible(false);
        m_insertVarBtn->setVisible(false);
        m_dirModeLabel->setVisible(false);
        m_dirModeCombo->setVisible(false);
    } else if (type == dep::StepType::ExtractArchive) {
        m_srcLabel->setText(QStringLiteral("压缩包路径:"));
        m_dstLabel->setText(QStringLiteral("解压目标目录:"));
        m_inspectArchiveBtn->setVisible(true);
        m_extractNowBtn->setVisible(true);
        m_cleanExtractBtn->setVisible(true);
        m_insertVarBtn->setVisible(false);
        m_dirModeLabel->setVisible(false);
        m_dirModeCombo->setVisible(false);
    } else if (type == dep::StepType::CopyDirectory || type == dep::StepType::MoveDirectory) {
        m_srcLabel->setText(QStringLiteral("源目录路径:"));
        m_dstLabel->setText(QStringLiteral("目标目录:"));
        m_dirModeLabel->setText(type == dep::StepType::MoveDirectory
                                    ? QStringLiteral("迁移方式:")
                                    : QStringLiteral("拷贝方式:"));
        m_inspectArchiveBtn->setVisible(false);
        m_extractNowBtn->setVisible(false);
        m_cleanExtractBtn->setVisible(false);
        m_insertVarBtn->setVisible(true);
        m_dirModeLabel->setVisible(true);
        m_dirModeCombo->setVisible(true);
    } else {
        m_srcLabel->setText(QStringLiteral("源文件路径:"));
        m_dstLabel->setText(QStringLiteral("目标目录/文件:"));
        m_inspectArchiveBtn->setVisible(false);
        m_extractNowBtn->setVisible(false);
        m_cleanExtractBtn->setVisible(false);
        m_insertVarBtn->setVisible(true);
        m_dirModeLabel->setVisible(false);
        m_dirModeCombo->setVisible(false);
    }
}

void DeployConfigPage::updatePreviewLabel()
{
    const auto type = static_cast<dep::StepType>(m_stepTypeCombo->currentData().toInt());
    if (type == dep::StepType::Group) {
        m_previewLabel->setText(QStringLiteral("大流程容器：可包含多个子流程或嵌套子组，禁用时将跳过全部子步骤"));
        m_previewLabel->setToolTip(QString());
        return;
    }
    const QString src = m_srcEdit->text().trimmed();
    const QString dst = m_dstEdit->text().trimmed();
    if (type == dep::StepType::CreateDirectory) {
        if (dst.isEmpty()) {
            m_previewLabel->setText(QStringLiteral("落盘预览：请填写要新建的目录路径"));
            m_previewLabel->setToolTip(QString());
        } else {
            const QString u = currentRunAsUserValue();
            const QString uTag = dep::isCurrentSystemUser(u) ? QString() : QStringLiteral("[%1] ").arg(u);
            m_previewLabel->setText(QStringLiteral("预览 %1新建目录(mkdir -p)：%2").arg(uTag, dst));
            m_previewLabel->setToolTip(m_previewLabel->text());
        }
        return;
    }
    if (type == dep::StepType::ModifyConfig) {
        if (dst.isEmpty()) {
            m_previewLabel->setText(QStringLiteral("落盘预览：请填写目标配置文件路径并点击“编辑修改规则”"));
            m_previewLabel->setToolTip(QString());
        } else {
            const QString u = currentRunAsUserValue();
            const QString uTag = dep::isCurrentSystemUser(u) ? QString() : QStringLiteral("[%1] ").arg(u);
            int enabledRules = 0;
            for (const dep::ConfigModifyRule &r : m_editingConfigRules) {
                if (r.enabled)
                    ++enabledRules;
            }
            QString permWarn;
            const QVector<dep::PlanVariable> vars = (m_currentPlanIdx >= 0 && m_currentPlanIdx < m_plans.size())
                ? m_plans.at(m_currentPlanIdx).variables
                : QVector<dep::PlanVariable>{};
            const QString resolvedDst = dep::resolveStepPath(dst, currentLastExtractDir(), vars);
            if (dep::isCurrentSystemUser(u) && QFileInfo::exists(resolvedDst)
                && !dep::isFileWritableByCurrentUser(resolvedDst)) {
                const QString owner = dep::fileOwnerName(resolvedDst);
                permWarn = QStringLiteral("  ⚠ 当前用户无写权限（属主：%1），请在上方“执行用户”切换为 %1")
                               .arg(owner.isEmpty() ? QStringLiteral("root") : owner);
            }
            m_previewLabel->setText(QStringLiteral("预览 %1配置修改（%2 条启用规则）：%3%4")
                                        .arg(uTag)
                                        .arg(enabledRules)
                                        .arg(dst, permWarn));
            m_previewLabel->setToolTip(m_previewLabel->text());
        }
        return;
    }
    if (type == dep::StepType::ExecuteSql) {
        const QString dbName = m_dbProfileCombo->currentText().isEmpty()
            ? QStringLiteral("未选择数据源")
            : m_dbProfileCombo->currentText();
        int enabledScripts = 0;
        for (const dep::SqlScriptItem &si : m_editingSqlScripts) {
            if (si.enabled)
                ++enabledScripts;
        }
        m_previewLabel->setText(QStringLiteral("预览 数据库/SQL：%1 | %2 个脚本%3%4")
                                    .arg(dbName)
                                    .arg(enabledScripts)
                                    .arg(m_editingSqlRollback.isEmpty() ? QString() : QStringLiteral(" | 含配对回退"))
                                    .arg(m_editingSqlVerifyQuery.isEmpty() ? QString() : QStringLiteral(" | 含SQL校验")));
        m_previewLabel->setToolTip(m_previewLabel->text());
        return;
    }
    if (src.isEmpty() || dst.isEmpty()) {
        m_previewLabel->setText(QStringLiteral("落盘预览：请填写源路径与目标路径"));
        m_previewLabel->setToolTip(QString());
        return;
    }
    if (type == dep::StepType::ExtractArchive) {
        if (m_cachedInspect.ok && m_cachedInspectPath == src) {
            QStringList summaryParts;
            if (!m_cachedInspect.topLevelDirs.isEmpty())
                summaryParts.append(QStringLiteral("目录[%1]").arg(m_cachedInspect.topLevelDirs.join(QStringLiteral(", "))));
            if (!m_cachedInspect.topLevelFiles.isEmpty())
                summaryParts.append(QStringLiteral("文件[%1]").arg(m_cachedInspect.topLevelFiles.join(QStringLiteral(", "))));
            const QString contentDesc = summaryParts.isEmpty()
                ? QStringLiteral("空包")
                : summaryParts.join(QStringLiteral(" "));
            m_previewLabel->setText(QStringLiteral("解压预检(%1文件): %2 → %3/")
                                        .arg(m_cachedInspect.fileCount)
                                        .arg(contentDesc, dst));
            QStringList tipLines;
            tipLines.append(QStringLiteral("压缩包：%1（共 %2 个文件）").arg(src).arg(m_cachedInspect.fileCount));
            tipLines.append(QStringLiteral("解压目标：%1").arg(dst));
            if (!m_cachedInspect.allSubDirs.isEmpty())
                tipLines.append(QStringLiteral("解压目录：%1").arg(m_cachedInspect.allSubDirs.join(QStringLiteral(", "))));
            const int showN = qMin(25, m_cachedInspect.allFiles.size());
            tipLines.append(QStringLiteral("解压文件清单："));
            for (int i = 0; i < showN; ++i)
                tipLines.append(QStringLiteral("  • %1").arg(m_cachedInspect.allFiles.at(i)));
            if (m_cachedInspect.allFiles.size() > showN)
                tipLines.append(QStringLiteral("  ... 另有 %1 个文件").arg(m_cachedInspect.allFiles.size() - showN));
            m_previewLabel->setToolTip(tipLines.join(QLatin1Char('\n')));
        } else {
            m_previewLabel->setText(QStringLiteral("预览：%1 → %2/（可点击“预检包内容”查看解压目录与文件名）")
                                        .arg(QFileInfo(src).fileName(), dst));
            m_previewLabel->setToolTip(QString());
        }
    } else if (type == dep::StepType::CopyDirectory || type == dep::StepType::MoveDirectory) {
        const auto mode = static_cast<dep::DirCopyMode>(m_dirModeCombo->currentData().toInt());
        const QString dirName = QFileInfo(src).fileName();
        const QString op = (type == dep::StepType::MoveDirectory) ? QStringLiteral("迁移(mv)") : QStringLiteral("拷贝");
        const QString u = currentRunAsUserValue();
        const QString uTag = dep::isCurrentSystemUser(u) ? QString() : QStringLiteral("[%1] ").arg(u);
        if (mode == dep::DirCopyMode::IncludeSelf)
            m_previewLabel->setText(QStringLiteral("预览 %1%2：%3 → %4/%3").arg(uTag, op, dirName, dst));
        else
            m_previewLabel->setText(QStringLiteral("预览 %1%2：%3/* → %4/*").arg(uTag, op, dirName, dst));
        m_previewLabel->setToolTip(m_previewLabel->text());
    } else {
        const QString u = currentRunAsUserValue();
        const QString uTag = dep::isCurrentSystemUser(u) ? QString() : QStringLiteral("[%1] ").arg(u);
        m_previewLabel->setText(QStringLiteral("预览 %1：%2 → %3")
                                    .arg(uTag, QFileInfo(src).fileName(), dep::resolveFileCopyTarget(src, dst)));
        m_previewLabel->setToolTip(m_previewLabel->text());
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

void DeployConfigPage::addTopGroup()
{
    if (m_currentPlanIdx < 0 || m_currentPlanIdx >= m_plans.size())
        return;
    dep::DeployPlan &p = m_plans[m_currentPlanIdx];
    dep::DeployStep g;
    g.id = QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
    g.type = dep::StepType::Group;
    g.name = QStringLiteral("大流程 %1").arg(p.steps.size() + 1);
    g.enabled = true;
    p.steps.append(g);
    m_currentStepPath = {p.steps.size() - 1};
    rebuildPlanTable();
    rebuildStepTree();
    loadStepIntoEditor(m_currentStepPath);
    persistAndNotify(QStringLiteral("已新增大流程：%1").arg(g.name));
}

void DeployConfigPage::addChildGroup()
{
    if (m_currentPlanIdx < 0 || m_currentPlanIdx >= m_plans.size())
        return;
    dep::DeployStep *sel = stepAtPath(m_currentStepPath);
    QVector<int> parentPath;
    QVector<dep::DeployStep> *targetVec = nullptr;
    if (sel && sel->isGroup()) {
        parentPath = m_currentStepPath;
        targetVec = &sel->children;
    } else if (!m_currentStepPath.isEmpty()) {
        int dummy = 0;
        targetVec = parentVectorAtPath(m_currentStepPath, &dummy);
        parentPath = m_currentStepPath.mid(0, m_currentStepPath.size() - 1);
    } else {
        targetVec = &m_plans[m_currentPlanIdx].steps;
    }

    dep::DeployStep g;
    g.id = QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
    g.type = dep::StepType::Group;
    g.name = QStringLiteral("子流程组 %1").arg(targetVec->size() + 1);
    g.enabled = true;
    targetVec->append(g);
    parentPath.append(targetVec->size() - 1);
    m_currentStepPath = parentPath;
    rebuildPlanTable();
    rebuildStepTree();
    loadStepIntoEditor(m_currentStepPath);
    persistAndNotify(QStringLiteral("已新增嵌套子流程组：%1").arg(g.name));
}

void DeployConfigPage::addChildStep()
{
    if (m_currentPlanIdx < 0 || m_currentPlanIdx >= m_plans.size())
        return;
    dep::DeployStep *sel = stepAtPath(m_currentStepPath);
    QVector<int> parentPath;
    QVector<dep::DeployStep> *targetVec = nullptr;
    if (sel && sel->isGroup()) {
        parentPath = m_currentStepPath;
        targetVec = &sel->children;
    } else if (!m_currentStepPath.isEmpty()) {
        int dummy = 0;
        targetVec = parentVectorAtPath(m_currentStepPath, &dummy);
        parentPath = m_currentStepPath.mid(0, m_currentStepPath.size() - 1);
    } else {
        targetVec = &m_plans[m_currentPlanIdx].steps;
    }

    dep::DeployStep s;
    s.id = QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
    s.type = targetVec->isEmpty() ? dep::StepType::ExtractArchive : dep::StepType::CopyDirectory;
    s.name = QStringLiteral("子流程 %1 - %2").arg(targetVec->size() + 1).arg(dep::stepTypeName(s.type));
    s.enabled = true;
    s.overwrite = true;
    s.dirCopyMode = dep::DirCopyMode::IncludeSelf;
    s.errorPolicy = dep::StepErrorPolicy::StopOnError;
    targetVec->append(s);
    parentPath.append(targetVec->size() - 1);
    m_currentStepPath = parentPath;
    rebuildPlanTable();
    rebuildStepTree();
    loadStepIntoEditor(m_currentStepPath);
    persistAndNotify(QStringLiteral("已新增子流程：%1，请在下方编辑后保存").arg(s.name));
}

void DeployConfigPage::saveCurrentStep()
{
    if (m_currentPlanIdx < 0 || m_currentPlanIdx >= m_plans.size())
        return;
    dep::DeployStep *s = stepAtPath(m_currentStepPath);
    if (!s) {
        addChildStep();
        s = stepAtPath(m_currentStepPath);
        if (!s)
            return;
    }
    s->type = static_cast<dep::StepType>(m_stepTypeCombo->currentData().toInt());
    const QString name = m_stepNameEdit->text().trimmed();
    s->name = name.isEmpty() ? dep::stepTypeName(s->type) : name;
    s->enabled = m_stepEnabledCheck->isChecked();
    s->overwrite = m_stepOverwriteCheck->isChecked();
    s->sourcePath = (s->isGroup() || s->type == dep::StepType::CreateDirectory
                     || s->type == dep::StepType::ModifyConfig
                     || s->type == dep::StepType::ExecuteSql)
        ? QString()
        : m_srcEdit->text().trimmed();
    s->targetPath = (s->isGroup() || s->type == dep::StepType::ExecuteSql)
        ? QString()
        : m_dstEdit->text().trimmed();
    s->dirCopyMode = static_cast<dep::DirCopyMode>(m_dirModeCombo->currentData().toInt());
    s->errorPolicy = static_cast<dep::StepErrorPolicy>(m_errorPolicyCombo->currentData().toInt());
    const QString u = currentRunAsUserValue();
    s->runAsUser = dep::isCurrentSystemUser(u) ? QString() : u;
    s->runAsPassword = s->runAsUser.isEmpty() ? QString() : m_runAsPwdEdit->text();
    s->configRules = (s->type == dep::StepType::ModifyConfig)
        ? m_editingConfigRules
        : QVector<dep::ConfigModifyRule>{};
    s->configEncoding = (s->type == dep::StepType::ModifyConfig)
        ? m_cfgEncodingCombo->currentData().toString()
        : QString();
    if (s->type == dep::StepType::ExecuteSql) {
        s->dbProfileId = m_dbProfileCombo->currentData().toString();
        s->sqlScripts = m_editingSqlScripts;
        s->sqlExpandVars = m_editingSqlExpandVars;
        s->sqlStopOnError = m_editingSqlStopOnError;
        s->sqlRollbackScript = m_editingSqlRollback;
        s->sqlVerifyQuery = m_editingSqlVerifyQuery;
        s->sqlVerifyExpected = m_editingSqlVerifyExpected;
        s->shellArgs = m_editingShellArgs;
    } else {
        s->dbProfileId.clear();
        s->sqlScripts.clear();
        s->sqlRollbackScript.clear();
        s->sqlVerifyQuery.clear();
        s->sqlVerifyExpected.clear();
        s->shellArgs.clear();
    }
    s->note = m_noteEdit->text().trimmed();

    rebuildPlanTable();
    rebuildStepTree();
    persistAndNotify(QStringLiteral("已保存节点：%1").arg(s->name));
}

void DeployConfigPage::moveStep(int delta)
{
    int idx = -1;
    QVector<dep::DeployStep> *vec = parentVectorAtPath(m_currentStepPath, &idx);
    if (!vec)
        return;
    const int target = idx + delta;
    if (target < 0 || target >= vec->size())
        return;
    std::swap((*vec)[idx], (*vec)[target]);
    m_currentStepPath.last() = target;
    rebuildStepTree();
    loadStepIntoEditor(m_currentStepPath);
    persistAndNotify(QStringLiteral("已调整流程同级顺序"));
}

void DeployConfigPage::deleteStep()
{
    int idx = -1;
    QVector<dep::DeployStep> *vec = parentVectorAtPath(m_currentStepPath, &idx);
    if (!vec)
        return;
    const QString removed = vec->at(idx).name;
    vec->removeAt(idx);
    if (vec->isEmpty()) {
        m_currentStepPath.removeLast();
    } else {
        m_currentStepPath.last() = qBound(0, idx, vec->size() - 1);
    }
    rebuildPlanTable();
    rebuildStepTree();
    loadStepIntoEditor(m_currentStepPath);
    persistAndNotify(QStringLiteral("已删除节点：%1").arg(removed));
}

bool DeployConfigPage::copySelectedStep()
{
    const dep::DeployStep *sel = stepAtPath(m_currentStepPath);
    if (!sel) {
        m_services.showStatus(StatusState::Info, QStringLiteral("请先选中要复制的大流程或子流程"));
        return false;
    }
    m_clipboardStep = *sel;
    if (m_pasteStepBtn)
        m_pasteStepBtn->setEnabled(true);
    m_services.showStatus(StatusState::Info,
                          QStringLiteral("已复制%1：%2（点击“粘贴”或按 Ctrl+V 插入）")
                              .arg(sel->isGroup() ? QStringLiteral("大流程") : QStringLiteral("子流程"), sel->name));
    return true;
}

bool DeployConfigPage::pasteStep()
{
    if (!m_clipboardStep.has_value() || m_currentPlanIdx < 0 || m_currentPlanIdx >= m_plans.size()) {
        m_services.showStatus(StatusState::Info, QStringLiteral("剪贴板为空，请先复制一个大流程或子流程"));
        return false;
    }

    const dep::DeployStep cloned = dep::cloneStepWithNewIds(*m_clipboardStep, true);
    dep::DeployStep *sel = stepAtPath(m_currentStepPath);
    QVector<int> newPath;

    if (sel && sel->isGroup() && !cloned.isGroup()) {
        // 选中了大流程且粘贴的是子流程：粘贴到该大流程末尾
        sel->children.append(cloned);
        newPath = m_currentStepPath;
        newPath.append(sel->children.size() - 1);
    } else if (!m_currentStepPath.isEmpty()) {
        // 同级紧跟当前节点之后粘贴（大流程贴在大流程后，子流程贴在子流程后）
        int idx = -1;
        QVector<dep::DeployStep> *vec = parentVectorAtPath(m_currentStepPath, &idx);
        if (vec) {
            const int insertPos = idx + 1;
            vec->insert(insertPos, cloned);
            newPath = m_currentStepPath;
            newPath.last() = insertPos;
        }
    } else {
        m_plans[m_currentPlanIdx].steps.append(cloned);
        newPath = {m_plans[m_currentPlanIdx].steps.size() - 1};
    }

    m_currentStepPath = newPath;
    rebuildPlanTable();
    rebuildStepTree();
    loadStepIntoEditor(m_currentStepPath);
    persistAndNotify(QStringLiteral("已粘贴节点：%1").arg(cloned.name));
    return true;
}

QString DeployConfigPage::currentRunAsUserValue() const
{
    if (!m_runAsUserCombo)
        return {};
    const QString text = m_runAsUserCombo->currentText().trimmed();
    const QString defaultLabel = QStringLiteral("当前用户 (%1)").arg(dep::currentSystemUser());
    if (text.isEmpty() || text == defaultLabel || text == dep::currentSystemUser())
        return {};
    return text;
}

void DeployConfigPage::updateRunAsPasswordState()
{
    if (!m_runAsPwdEdit)
        return;
    const bool needPwd = !dep::isCurrentSystemUser(currentRunAsUserValue());
    m_runAsPwdEdit->setEnabled(needPwd);
    if (!needPwd)
        m_runAsPwdEdit->clear();
}

void DeployConfigPage::abort()
{
    if (m_runner)
        m_runner->abort();
}

QString DeployConfigPage::currentLastExtractDir() const
{
    if (m_currentPlanIdx < 0 || m_currentPlanIdx >= m_plans.size())
        return {};
    const QVector<dep::FlattenedStep> flat = dep::flattenPlanSteps(m_plans.at(m_currentPlanIdx));
    QString lastDir;
    for (const dep::FlattenedStep &fs : flat) {
        if (fs.step.type == dep::StepType::ExtractArchive && !fs.step.targetPath.trimmed().isEmpty())
            lastDir = dep::resolveStepPath(fs.step.targetPath, lastDir);
    }
    return lastDir;
}

void DeployConfigPage::browseSource()
{
    const auto type = static_cast<dep::StepType>(m_stepTypeCombo->currentData().toInt());
    QString startDir = m_srcEdit->text().trimmed();
    const QString extractDir = currentLastExtractDir();
    if (type != dep::StepType::ExtractArchive) {
        if (startDir.isEmpty() || startDir.startsWith(QStringLiteral("${EXTRACT_DIR}"))) {
            const QString resolved = dep::resolveStepPath(startDir.isEmpty() ? QStringLiteral("${EXTRACT_DIR}") : startDir,
                                                          extractDir);
            if (!resolved.isEmpty() && QFileInfo::exists(resolved))
                startDir = resolved;
            else if (!extractDir.isEmpty() && QDir(extractDir).exists())
                startDir = extractDir;
        }
    }

    QString picked;
    if (type == dep::StepType::ExtractArchive) {
        picked = QFileDialog::getOpenFileName(
            this, QStringLiteral("选择安装包压缩文件"), startDir,
            QStringLiteral("压缩包 (*.tar.gz *.tgz *.tar *.tar.bz2 *.tar.xz *.zip);;所有文件 (*)"));
    } else if (type == dep::StepType::CopyDirectory || type == dep::StepType::MoveDirectory) {
        picked = QFileDialog::getExistingDirectory(this, QStringLiteral("选择源目录"), startDir);
    } else {
        picked = QFileDialog::getOpenFileName(this, QStringLiteral("选择源文件"), startDir);
    }
    if (!picked.isEmpty()) {
        m_srcEdit->setText(picked);
        if (type == dep::StepType::ExtractArchive) {
            if (m_dstEdit->text().trimmed().isEmpty()) {
                const QFileInfo fi(picked);
                m_dstEdit->setText(fi.dir().filePath(fi.completeBaseName() + QStringLiteral("_extracted")));
            }
            inspectCurrentArchiveFromCache();
        }
    }
}

void DeployConfigPage::setAsyncButtonsEnabled(bool enabled)
{
    m_inspectArchiveBtn->setEnabled(enabled);
    m_extractNowBtn->setEnabled(enabled);
    m_cleanExtractBtn->setEnabled(enabled);
    m_insertVarBtn->setEnabled(enabled);
}

void DeployConfigPage::inspectCurrentArchiveFromCache()
{
    const QString src = m_srcEdit->text().trimmed();
    dep::ArchiveInspectResult cached;
    if (!src.isEmpty() && dep::tryGetCachedArchiveLayout(src, &cached)) {
        m_cachedInspectPath = src;
        m_cachedInspect = cached;
    } else {
        m_cachedInspectPath.clear();
        m_cachedInspect = dep::ArchiveInspectResult{};
    }
    updatePreviewLabel();
}

void DeployConfigPage::openArchivePreviewDialog()
{
    if (m_runner->isRunning())
        return;
    const QString src = m_srcEdit->text().trimmed();
    const QString dst = m_dstEdit->text().trimmed();
    if (src.isEmpty()) {
        m_services.showStatus(StatusState::Error, QStringLiteral("请先填写或选择压缩包路径"));
        return;
    }

    dep::ArchiveInspectResult cached;
    if (dep::tryGetCachedArchiveLayout(src, &cached)) {
        m_cachedInspectPath = src;
        m_cachedInspect = cached;
        updatePreviewLabel();
        if (!cached.ok) {
            m_services.showStatus(StatusState::Error, cached.error);
            return;
        }
        ArchiveTreeDialog::Source item;
        item.label = QFileInfo(src).fileName();
        item.baseExpr = dst;
        item.archivePath = src;
        item.inspect = cached;
        ArchiveTreeDialog dlg(ArchiveTreeDialog::Mode::PreviewOnly, {item}, this);
        dlg.exec();
        return;
    }

    m_taskKind = AsyncTaskKind::InspectPreview;
    setAsyncButtonsEnabled(false);
    m_runner->start(QStringLiteral("正在扫描压缩包 %1").arg(QFileInfo(src).fileName()),
                    [this, src, dst](TaskControl &ctl, QString *errOut) -> bool {
                        const dep::ArchiveInspectResult res = dep::inspectArchiveLayout(
                            src, [&ctl]() { return ctl.isCancelRequested(); });
                        if (ctl.isCancelRequested())
                            return false;
                        if (!res.ok) {
                            if (errOut)
                                *errOut = res.error;
                            return false;
                        }
                        QMutexLocker lock(&m_asyncMutex);
                        m_pendingPreviewPath = src;
                        m_pendingPreviewDst = dst;
                        m_pendingPreviewRes = res;
                        return true;
                    });
}

void DeployConfigPage::extractCurrentArchiveNow()
{
    if (m_runner->isRunning())
        return;
    const QString src = m_srcEdit->text().trimmed();
    const QString dst = m_dstEdit->text().trimmed();
    if (src.isEmpty() || dst.isEmpty()) {
        m_services.showStatus(StatusState::Error, QStringLiteral("请先填写压缩包路径与解压目标目录"));
        return;
    }

    dep::DeployStep tmpStep;
    tmpStep.id = QStringLiteral("preview-extract");
    tmpStep.name = m_stepNameEdit->text().trimmed().isEmpty()
        ? QStringLiteral("配置页预解压")
        : m_stepNameEdit->text().trimmed();
    tmpStep.type = dep::StepType::ExtractArchive;
    tmpStep.enabled = true;
    tmpStep.sourcePath = src;
    tmpStep.targetPath = dst;

    m_taskKind = AsyncTaskKind::Extract;
    setAsyncButtonsEnabled(false);
    m_runner->start(QStringLiteral("正在解压 %1").arg(QFileInfo(src).fileName()),
                    [tmpStep](TaskControl &ctl, QString *errOut) -> bool {
                        const dep::StepExecutionRecord rec = dep::executeStep(
                            tmpStep, 0, QString(), QString(),
                            [&ctl]() { return ctl.isCancelRequested(); });
                        if (rec.state != dep::StepRunState::Success) {
                            if (errOut)
                                *errOut = rec.errorMessage.isEmpty() ? rec.summary : rec.errorMessage;
                            return false;
                        }
                        return true;
                    });
}

void DeployConfigPage::cleanCurrentExtractDir()
{
    if (m_runner->isRunning())
        return;
    const QString dst = m_dstEdit->text().trimmed();
    QString reason;
    if (!dep::isSafeCleanableDir(dst, &reason)) {
        m_services.logWarning(reason);
        m_services.showStatus(StatusState::Error, reason);
        return;
    }
    const QString absDst = QFileInfo(dst).absoluteFilePath();
    if (!QDir(absDst).exists()) {
        m_services.showStatus(StatusState::Info, QStringLiteral("解压目标目录不存在，无需清理：%1").arg(absDst));
        return;
    }

    const auto reply = QMessageBox::question(
        this,
        QStringLiteral("确认删除解压目录"),
        QStringLiteral("确定要递归删除以下解压目录及其全部文件吗？\n\n%1").arg(absDst),
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::No);
    if (reply != QMessageBox::Yes)
        return;

    m_taskKind = AsyncTaskKind::Clean;
    setAsyncButtonsEnabled(false);
    m_runner->start(QStringLiteral("正在清理 %1").arg(QFileInfo(absDst).fileName()),
                    [this, absDst](TaskControl &, QString *errOut) -> bool {
                        if (!QDir(absDst).removeRecursively()) {
                            if (errOut)
                                *errOut = QStringLiteral("删除解压目录失败（请检查权限或文件占用）：%1").arg(absDst);
                            return false;
                        }
                        QMutexLocker lock(&m_asyncMutex);
                        m_pendingCleanDir = absDst;
                        return true;
                    });
}

void DeployConfigPage::showExtractedSourceDialog()
{
    if (m_runner->isRunning())
        return;
    if (m_currentPlanIdx < 0 || m_currentPlanIdx >= m_plans.size())
        return;

    const auto curType = static_cast<dep::StepType>(m_stepTypeCombo->currentData().toInt());
    const ArchiveTreeDialog::Mode dlgMode = (curType == dep::StepType::CopyDirectory
                                             || curType == dep::StepType::MoveDirectory)
        ? ArchiveTreeDialog::Mode::PickDirectory
        : ArchiveTreeDialog::Mode::PickFile;

    const QVector<dep::FlattenedStep> flat = dep::flattenPlanSteps(m_plans.at(m_currentPlanIdx));
    QVector<dep::FlattenedStep> extractSteps;
    for (const dep::FlattenedStep &fs : flat) {
        if (fs.step.type == dep::StepType::ExtractArchive)
            extractSteps.append(fs);
    }

    if (extractSteps.isEmpty()) {
        m_services.showStatus(StatusState::Error, QStringLiteral("当前方案尚无“解压缩”流程，请先配置解压步骤"));
        return;
    }

    bool allCached = true;
    QVector<ArchiveTreeDialog::Source> cachedSources;
    cachedSources.reserve(extractSteps.size());
    for (int i = 0; i < extractSteps.size(); ++i) {
        const dep::FlattenedStep &es = extractSteps.at(i);
        const bool isLastExtract = (i == extractSteps.size() - 1);
        ArchiveTreeDialog::Source src;
        src.label = QStringLiteral("#%1 %2").arg(es.hierarchyNo, es.step.name);
        src.baseExpr = isLastExtract ? QStringLiteral("${EXTRACT_DIR}") : es.step.targetPath.trimmed();
        src.archivePath = es.step.sourcePath.trimmed();
        if (!dep::tryGetCachedArchiveLayout(src.archivePath, &src.inspect))
            allCached = false;
        cachedSources.append(src);
    }

    if (allCached) {
        ArchiveTreeDialog dlg(dlgMode, cachedSources, this);
        if (dlg.exec() == QDialog::Accepted && !dlg.selectedPathExpression().isEmpty()) {
            m_srcEdit->setText(dlg.selectedPathExpression());
            m_srcEdit->setFocus();
        }
        return;
    }

    m_taskKind = AsyncTaskKind::InspectPick;
    setAsyncButtonsEnabled(false);
    m_runner->start(QStringLiteral("正在扫描 %1 个前置压缩包").arg(extractSteps.size()),
                    [this, dlgMode, cachedSources](TaskControl &ctl, QString *) mutable -> bool {
                        for (int i = 0; i < cachedSources.size(); ++i) {
                            if (ctl.isCancelRequested())
                                return false;
                            if (!cachedSources[i].inspect.ok) {
                                cachedSources[i].inspect = dep::inspectArchiveLayout(
                                    cachedSources[i].archivePath,
                                    [&ctl]() { return ctl.isCancelRequested(); });
                            }
                        }
                        if (ctl.isCancelRequested())
                            return false;
                        QMutexLocker lock(&m_asyncMutex);
                        m_pendingPickMode = dlgMode;
                        m_pendingPickSources = cachedSources;
                        return true;
                    });
}

void DeployConfigPage::browseTarget()
{
    const auto type = static_cast<dep::StepType>(m_stepTypeCombo->currentData().toInt());
    QString picked;
    if (type == dep::StepType::ModifyConfig) {
        picked = QFileDialog::getOpenFileName(
            this, QStringLiteral("选择目标配置文件"), m_dstEdit->text(),
            QStringLiteral("配置文件 (*.ini *.conf *.cfg *.properties *.env *.xml *.yaml *.yml *.json *.sh);;所有文件 (*)"));
    } else {
        picked = QFileDialog::getExistingDirectory(
            this, QStringLiteral("选择目标目录"), m_dstEdit->text());
    }
    if (!picked.isEmpty())
        m_dstEdit->setText(picked);
}

void DeployConfigPage::updatePlanVarsButtonText()
{
    if (!m_planVarsBtn)
        return;
    const int n = (m_currentPlanIdx >= 0 && m_currentPlanIdx < m_plans.size())
        ? m_plans.at(m_currentPlanIdx).variables.size()
        : 0;
    m_planVarsBtn->setText(n > 0 ? QStringLiteral("环境变量 (%1)").arg(n)
                                 : QStringLiteral("环境变量"));
}

void DeployConfigPage::updateConfigRulesButtonText()
{
    if (!m_editRulesBtn)
        return;
    int enabledCount = 0;
    for (const dep::ConfigModifyRule &r : m_editingConfigRules) {
        if (r.enabled)
            ++enabledCount;
    }
    m_editRulesBtn->setText(QStringLiteral("编辑修改规则 (%1/%2)")
                                .arg(enabledCount)
                                .arg(m_editingConfigRules.size()));
}

void DeployConfigPage::editPlanVariables()
{
    if (m_currentPlanIdx < 0 || m_currentPlanIdx >= m_plans.size())
        return;
    dep::DeployPlan &plan = m_plans[m_currentPlanIdx];
    const QMap<QString, QStringList> usage = dep::collectPlanVariableUsage(plan);
    PlanVariablesDialog dlg(plan.variables, usage, this);
    if (dlg.exec() == QDialog::Accepted) {
        plan.variables = dlg.variables();
        updatePlanVarsButtonText();
        persistAndNotify(QStringLiteral("已更新方案环境变量（共 %1 项）").arg(plan.variables.size()));
    }
}

void DeployConfigPage::updateDbProfilesButtonText()
{
    if (!m_dbProfilesBtn)
        return;
    const int n = (m_currentPlanIdx >= 0 && m_currentPlanIdx < m_plans.size())
        ? m_plans.at(m_currentPlanIdx).dbProfiles.size()
        : 0;
    m_dbProfilesBtn->setText(n > 0 ? QStringLiteral("数据源 (%1)").arg(n)
                                   : QStringLiteral("数据源"));
}

void DeployConfigPage::updateAllConfigsButtonText()
{
    if (!m_allConfigsBtn)
        return;
    const int n = (m_currentPlanIdx >= 0 && m_currentPlanIdx < m_plans.size())
        ? dep::extractAllConfigRows(m_plans.at(m_currentPlanIdx)).size()
        : 0;
    m_allConfigsBtn->setText(n > 0 ? QStringLiteral("配置总表 (%1)").arg(n)
                                   : QStringLiteral("配置总表"));
}

void DeployConfigPage::editAllConfigsSheet()
{
    if (m_currentPlanIdx < 0 || m_currentPlanIdx >= m_plans.size())
        return;
    dep::DeployPlan &plan = m_plans[m_currentPlanIdx];
    const QVector<dep::MasterConfigRow> initialRows = dep::extractAllConfigRows(plan);
    AllConfigsDialog dlg(initialRows, this);
    if (dlg.exec() == QDialog::Accepted) {
        const QVector<dep::MasterConfigRow> editedRows = dlg.rows();
        int updated = 0;
        int created = 0;
        dep::applyMasterConfigRowsToPlan(&plan, editedRows, /*replaceAllConfigSteps=*/true, &updated, &created);
        rebuildPlanTable();
        rebuildStepTree();
        loadStepIntoEditor(m_currentStepPath);
        updateAllConfigsButtonText();
        persistAndNotify(QStringLiteral("已从配置总表同步 %1 个配置步骤（共 %2 条规则）")
                             .arg(updated + created)
                             .arg(editedRows.size()));
    }
}

void DeployConfigPage::updateSqlScriptsButtonText()
{
    if (!m_editSqlScriptsBtn)
        return;
    int enabledCount = 0;
    for (const dep::SqlScriptItem &si : m_editingSqlScripts) {
        if (si.enabled)
            ++enabledCount;
    }
    m_editSqlScriptsBtn->setText(QStringLiteral("编排 SQL/Shell 脚本 (%1/%2)")
                                     .arg(enabledCount)
                                     .arg(m_editingSqlScripts.size()));
}

void DeployConfigPage::rebuildDbProfileCombo()
{
    if (!m_dbProfileCombo)
        return;
    const QString prevId = m_dbProfileCombo->currentData().toString();
    m_dbProfileCombo->clear();
    if (m_currentPlanIdx < 0 || m_currentPlanIdx >= m_plans.size())
        return;
    const dep::DeployPlan &plan = m_plans.at(m_currentPlanIdx);
    for (const dep::DbConnectionProfile &dp : plan.dbProfiles) {
        m_dbProfileCombo->addItem(
            QStringLiteral("%1 [%2]").arg(dp.name, dep::dbEngineName(dp.engine)),
            dp.id);
    }
    if (!prevId.isEmpty()) {
        const int idx = m_dbProfileCombo->findData(prevId);
        if (idx >= 0)
            m_dbProfileCombo->setCurrentIndex(idx);
    }
}

void DeployConfigPage::editDbProfiles()
{
    if (m_currentPlanIdx < 0 || m_currentPlanIdx >= m_plans.size())
        return;
    dep::DeployPlan &plan = m_plans[m_currentPlanIdx];
    DbProfilesDialog dlg(plan.dbProfiles, plan.variables, this);
    if (dlg.exec() == QDialog::Accepted) {
        plan.dbProfiles = dlg.profiles();
        updateDbProfilesButtonText();
        rebuildDbProfileCombo();
        rebuildStepTree();
        persistAndNotify(QStringLiteral("已更新方案数据源配置（共 %1 个）").arg(plan.dbProfiles.size()));
    }
}

void DeployConfigPage::editSqlScripts()
{
    const QVector<dep::PlanVariable> vars = (m_currentPlanIdx >= 0 && m_currentPlanIdx < m_plans.size())
        ? m_plans.at(m_currentPlanIdx).variables
        : QVector<dep::PlanVariable>{};
    dep::DeployStep tmp;
    tmp.sqlScripts = m_editingSqlScripts;
    tmp.sqlExpandVars = m_editingSqlExpandVars;
    tmp.sqlStopOnError = m_editingSqlStopOnError;
    tmp.sqlRollbackScript = m_editingSqlRollback;
    tmp.sqlVerifyQuery = m_editingSqlVerifyQuery;
    tmp.sqlVerifyExpected = m_editingSqlVerifyExpected;
    tmp.shellArgs = m_editingShellArgs;

    SqlStepConfigDialog dlg(tmp, currentLastExtractDir(), vars, this);
    if (dlg.exec() == QDialog::Accepted) {
        m_editingSqlScripts = dlg.sqlScripts();
        m_editingSqlExpandVars = dlg.sqlExpandVars();
        m_editingSqlStopOnError = dlg.sqlStopOnError();
        m_editingSqlRollback = dlg.sqlRollbackScript();
        m_editingSqlVerifyQuery = dlg.sqlVerifyQuery();
        m_editingSqlVerifyExpected = dlg.sqlVerifyExpected();
        m_editingShellArgs = dlg.shellArgs();
        updateSqlScriptsButtonText();
        updatePreviewLabel();
        m_services.showStatus(StatusState::Info,
                              QStringLiteral("已更新 %1 个 SQL/Shell 脚本（请点击“保存节点”写入方案）")
                                  .arg(m_editingSqlScripts.size()));
    }
}

void DeployConfigPage::editConfigRules()
{
    const QVector<dep::PlanVariable> vars = (m_currentPlanIdx >= 0 && m_currentPlanIdx < m_plans.size())
        ? m_plans.at(m_currentPlanIdx).variables
        : QVector<dep::PlanVariable>{};
    const QString extractDir = currentLastExtractDir();
    const QString targetPath = m_dstEdit->text().trimmed();
    const QString runUser = currentRunAsUserValue();
    const QString runPwd = dep::isCurrentSystemUser(runUser) ? QString() : m_runAsPwdEdit->text();
    const QString fileEnc = m_cfgEncodingCombo ? m_cfgEncodingCombo->currentData().toString() : QString();
    ConfigRulesDialog dlg(targetPath, m_editingConfigRules, extractDir, vars, this, runUser, runPwd, fileEnc);
    if (dlg.exec() == QDialog::Accepted) {
        m_editingConfigRules = dlg.rules();
        updateConfigRulesButtonText();
        updatePreviewLabel();
        m_services.showStatus(StatusState::Info,
                              QStringLiteral("已更新 %1 条配置修改规则（请点击“保存当前节点”写入方案）")
                                  .arg(m_editingConfigRules.size()));
    }
}

void DeployConfigPage::previewConfigDiff()
{
    const QVector<dep::PlanVariable> vars = (m_currentPlanIdx >= 0 && m_currentPlanIdx < m_plans.size())
        ? m_plans.at(m_currentPlanIdx).variables
        : QVector<dep::PlanVariable>{};
    const QString extractDir = currentLastExtractDir();
    const QString targetPath = m_dstEdit->text().trimmed();
    if (targetPath.isEmpty()) {
        m_services.showStatus(StatusState::Error, QStringLiteral("请先填写目标配置文件路径"));
        return;
    }
    const QString runUser = currentRunAsUserValue();
    const QString runPwd = dep::isCurrentSystemUser(runUser) ? QString() : m_runAsPwdEdit->text();
    const QString fileEnc = m_cfgEncodingCombo ? m_cfgEncodingCombo->currentData().toString() : QString();
    ConfigRulesDialog::showDiffPreview(targetPath, m_editingConfigRules, extractDir, vars, this, runUser, runPwd, fileEnc);
}

void DeployConfigPage::persistAndNotify(const QString &statusMsg)
{
    QString err;
    if (!dep::saveDeployPlans(m_services.dataDir(), m_plans, &err)) {
        m_services.logError(err);
        m_services.showStatus(StatusState::Error, err);
        return;
    }
    updateAllConfigsButtonText();
    m_services.logInfo(statusMsg);
    m_services.showStatus(StatusState::Success, statusMsg);
    emit plansChanged(m_plans, m_currentPlanIdx);
}

} // namespace tw
