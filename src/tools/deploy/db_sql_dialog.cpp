#include "tools/deploy/db_sql_dialog.h"

#include "shell/frozen_views.h"
#include "shell/page_chrome.h"
#include "shell/theme.h"

#include <QBrush>
#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidgetItem>
#include <QUuid>
#include <QVBoxLayout>

namespace tw {

// ============================================================================
// DbProfilesDialog
// ============================================================================

DbProfilesDialog::DbProfilesDialog(const QVector<dep::DbConnectionProfile> &profiles,
                                   const QVector<dep::PlanVariable> &planVars,
                                   QWidget *parent)
    : QDialog(parent)
    , m_profiles(profiles)
    , m_planVars(planVars)
{
    setWindowTitle(QStringLiteral("方案级数据源管理（达梦 disql / 金仓 ksql / Shell / SQLite）"));
    resize(860, 520);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(10, 10, 10, 10);
    root->setSpacing(6);

    root->addWidget(ui::makeLabel(
        QStringLiteral("多个 SQL/Shell 步骤可共用同一数据源；密码仅在当前会话内存中防窥保存，绝不写入 plans.json 或日志。"),
        "hint"));

    auto *toolRow = new QHBoxLayout;
    QPushButton *addDmBtn = ui::makeActionButton(QStringLiteral("新增达梦 DM8"), QStringLiteral("add"));
    QPushButton *addKbBtn = new QPushButton(QStringLiteral("新增金仓 ksql"));
    QPushButton *addShBtn = new QPushButton(QStringLiteral("新增 Shell/disql"));
    QPushButton *delBtn = ui::makeActionButton(QStringLiteral("删除选中"), QStringLiteral("delete"));
    QPushButton *testBtn = ui::makeActionButton(QStringLiteral("测试连接 / 探测客户端"), QStringLiteral("play"));
    toolRow->addWidget(addDmBtn);
    toolRow->addWidget(addKbBtn);
    toolRow->addWidget(addShBtn);
    toolRow->addWidget(delBtn);
    toolRow->addStretch(1);
    toolRow->addWidget(testBtn);
    root->addLayout(toolRow);

    m_table = new FrozenColumnTableWidget(2);
    ui::configureDataTable(m_table,
                           {QStringLiteral("数据源名称"),
                            QStringLiteral("数据库类型"),
                            QStringLiteral("主机:端口"),
                            QStringLiteral("库名/模式/文件"),
                            QStringLiteral("用户名"),
                            QStringLiteral("客户端路径")});
    m_table->setColumnWidth(0, 165);
    m_table->setColumnWidth(1, 145);
    m_table->setColumnWidth(2, 130);
    m_table->setColumnWidth(3, 165);
    m_table->setColumnWidth(4, 95);
    m_table->setColumnWidth(5, 160);
    m_table->syncFrozenColumns();
    root->addWidget(m_table, 1);

    auto *form = new QGridLayout;
    form->setHorizontalSpacing(8);
    form->setVerticalSpacing(5);

    m_nameEdit = new QLineEdit;
    m_engineCombo = new QComboBox;
    m_engineCombo->addItem(dep::dbEngineName(dep::DbEngineType::DamengDisql), static_cast<int>(dep::DbEngineType::DamengDisql));
    m_engineCombo->addItem(dep::dbEngineName(dep::DbEngineType::KingbaseKsql), static_cast<int>(dep::DbEngineType::KingbaseKsql));
    m_engineCombo->addItem(dep::dbEngineName(dep::DbEngineType::ShellDisql), static_cast<int>(dep::DbEngineType::ShellDisql));
    m_engineCombo->addItem(dep::dbEngineName(dep::DbEngineType::Sqlite3), static_cast<int>(dep::DbEngineType::Sqlite3));
    m_engineCombo->addItem(dep::dbEngineName(dep::DbEngineType::CustomCli), static_cast<int>(dep::DbEngineType::CustomCli));

    m_hostEdit = new QLineEdit;
    m_hostEdit->setPlaceholderText(QStringLiteral("127.0.0.1 或 ${DB_HOST}"));
    m_portSpin = new QSpinBox;
    m_portSpin->setRange(1, 65535);
    m_portSpin->setValue(5236);
    m_dbEdit = new QLineEdit;
    m_dbEdit->setPlaceholderText(QStringLiteral("库名/模式名 或 SQLite 文件路径"));
    m_userEdit = new QLineEdit;
    m_userEdit->setPlaceholderText(QStringLiteral("SYSDBA / system"));
    m_pwdEdit = new QLineEdit;
    m_pwdEdit->setEchoMode(QLineEdit::Password);
    m_pwdEdit->setPlaceholderText(QStringLiteral("防窥输入（绝不落盘）"));

    m_clientEdit = new QLineEdit;
    m_clientEdit->setPlaceholderText(QStringLiteral("留空自动探测 $DM_HOME/bin/disql 或 PATH"));
    QPushButton *browseClientBtn = new QPushButton(QStringLiteral("浏览"));
    m_charsetCombo = new QComboBox;
    m_charsetCombo->setEditable(true);
    m_charsetCombo->addItems({QStringLiteral("UTF-8"), QStringLiteral("GB18030"), QStringLiteral("GBK")});

    m_customTmplEdit = new QLineEdit;
    m_customTmplEdit->setPlaceholderText(QStringLiteral("仅自定义 CLI：{host} {port} {database} {user} {password} {script}"));

    QPushButton *applyBtn = ui::makeActionButton(QStringLiteral("应用修改"), QStringLiteral("save"));

    form->addWidget(ui::makeLabel(QStringLiteral("名称:"), "fieldLabel"), 0, 0);
    form->addWidget(m_nameEdit, 0, 1);
    form->addWidget(ui::makeLabel(QStringLiteral("类型:"), "fieldLabel"), 0, 2);
    form->addWidget(m_engineCombo, 0, 3);
    form->addWidget(ui::makeLabel(QStringLiteral("编码:"), "fieldLabel"), 0, 4);
    form->addWidget(m_charsetCombo, 0, 5);

    form->addWidget(ui::makeLabel(QStringLiteral("主机:"), "fieldLabel"), 1, 0);
    form->addWidget(m_hostEdit, 1, 1);
    form->addWidget(ui::makeLabel(QStringLiteral("端口:"), "fieldLabel"), 1, 2);
    form->addWidget(m_portSpin, 1, 3);
    form->addWidget(ui::makeLabel(QStringLiteral("库/文件:"), "fieldLabel"), 1, 4);
    form->addWidget(m_dbEdit, 1, 5);

    form->addWidget(ui::makeLabel(QStringLiteral("用户名:"), "fieldLabel"), 2, 0);
    form->addWidget(m_userEdit, 2, 1);
    form->addWidget(ui::makeLabel(QStringLiteral("密码:"), "fieldLabel"), 2, 2);
    form->addWidget(m_pwdEdit, 2, 3);
    form->addWidget(ui::makeLabel(QStringLiteral("客户端:"), "fieldLabel"), 2, 4);
    auto *cliRow = new QHBoxLayout;
    cliRow->setContentsMargins(0, 0, 0, 0);
    cliRow->setSpacing(4);
    cliRow->addWidget(m_clientEdit, 1);
    cliRow->addWidget(browseClientBtn);
    form->addLayout(cliRow, 2, 5);

    form->addWidget(ui::makeLabel(QStringLiteral("自定义模板:"), "fieldLabel"), 3, 0);
    form->addWidget(m_customTmplEdit, 3, 1, 1, 4);
    form->addWidget(applyBtn, 3, 5);
    root->addLayout(form);

    auto *btnRow = new QHBoxLayout;
    btnRow->addStretch(1);
    QPushButton *cancelBtn = new QPushButton(QStringLiteral("取消"));
    QPushButton *okBtn = ui::makeActionButton(QStringLiteral("确定保存数据源"), QStringLiteral("save"));
    btnRow->addWidget(cancelBtn);
    btnRow->addWidget(okBtn);
    root->addLayout(btnRow);

    auto addPreset = [this](dep::DbEngineType eng, const QString &name, int port, const QString &user) {
        dep::DbConnectionProfile p;
        p.id = QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
        p.name = name;
        p.engine = eng;
        p.host = QStringLiteral("127.0.0.1");
        p.port = port;
        p.username = user;
        p.charset = QStringLiteral("UTF-8");
        m_profiles.append(p);
        rebuildTable();
        loadProfileIntoEditor(m_profiles.size() - 1);
    };

    connect(addDmBtn, &QPushButton::clicked, this, [addPreset]() {
        addPreset(dep::DbEngineType::DamengDisql, QStringLiteral("达梦 DM8 主库"), 5236, QStringLiteral("SYSDBA"));
    });
    connect(addKbBtn, &QPushButton::clicked, this, [addPreset]() {
        addPreset(dep::DbEngineType::KingbaseKsql, QStringLiteral("人大金仓主库"), 54321, QStringLiteral("system"));
    });
    connect(addShBtn, &QPushButton::clicked, this, [addPreset]() {
        addPreset(dep::DbEngineType::ShellDisql, QStringLiteral("Shell 脚本环境 (含 disql)"), 5236, QStringLiteral("SYSDBA"));
    });
    connect(delBtn, &QPushButton::clicked, this, [this]() {
        if (m_currentRow >= 0 && m_currentRow < m_profiles.size()) {
            m_profiles.removeAt(m_currentRow);
            m_currentRow = qMin(m_currentRow, m_profiles.size() - 1);
            rebuildTable();
            loadProfileIntoEditor(m_currentRow);
        }
    });
    connect(testBtn, &QPushButton::clicked, this, &DbProfilesDialog::testCurrentProfile);
    connect(browseClientBtn, &QPushButton::clicked, this, [this]() {
        const QString p = QFileDialog::getOpenFileName(this, QStringLiteral("选择数据库客户端可执行文件"), m_clientEdit->text());
        if (!p.isEmpty())
            m_clientEdit->setText(p);
    });
    connect(m_engineCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        if (!m_loadingUi)
            updateEngineFieldHints();
    });
    connect(m_table, &QTableWidget::currentCellChanged, this, [this](int row, int, int, int) {
        if (!m_loadingUi && row >= 0) {
            saveCurrentEditor();
            loadProfileIntoEditor(row);
        }
    });
    connect(applyBtn, &QPushButton::clicked, this, &DbProfilesDialog::saveCurrentEditor);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    connect(okBtn, &QPushButton::clicked, this, [this]() {
        saveCurrentEditor();
        accept();
    });

    rebuildTable();
    if (!m_profiles.isEmpty())
        loadProfileIntoEditor(0);
}

void DbProfilesDialog::rebuildTable()
{
    m_loadingUi = true;
    m_table->setRowCount(0);
    for (int i = 0; i < m_profiles.size(); ++i) {
        const dep::DbConnectionProfile &p = m_profiles.at(i);
        m_table->insertRow(i);
        m_table->setRowHeight(i, 26);
        m_table->setItem(i, 0, new QTableWidgetItem(p.name));
        m_table->setItem(i, 1, new QTableWidgetItem(dep::dbEngineName(p.engine)));
        const QString hp = (p.engine == dep::DbEngineType::Sqlite3)
            ? QStringLiteral("本地文件")
            : QStringLiteral("%1:%2").arg(p.host).arg(p.port);
        m_table->setItem(i, 2, new QTableWidgetItem(hp));
        m_table->setItem(i, 3, new QTableWidgetItem(p.database));
        m_table->setItem(i, 4, new QTableWidgetItem(p.username));
        m_table->setItem(i, 5, new QTableWidgetItem(p.clientPath.isEmpty() ? QStringLiteral("自动探测") : p.clientPath));
    }
    if (m_currentRow >= 0 && m_currentRow < m_table->rowCount())
        m_table->selectRow(m_currentRow);
    m_loadingUi = false;
}

void DbProfilesDialog::loadProfileIntoEditor(int row)
{
    m_currentRow = (row >= 0 && row < m_profiles.size()) ? row : -1;
    m_loadingUi = true;
    if (m_currentRow < 0) {
        m_nameEdit->clear();
        m_hostEdit->clear();
        m_dbEdit->clear();
        m_userEdit->clear();
        m_pwdEdit->clear();
        m_clientEdit->clear();
        m_customTmplEdit->clear();
        m_loadingUi = false;
        return;
    }
    const dep::DbConnectionProfile &p = m_profiles.at(m_currentRow);
    m_nameEdit->setText(p.name);
    const int idx = m_engineCombo->findData(static_cast<int>(p.engine));
    if (idx >= 0)
        m_engineCombo->setCurrentIndex(idx);
    m_hostEdit->setText(p.host);
    m_portSpin->setValue(p.port);
    m_dbEdit->setText(p.database);
    m_userEdit->setText(p.username);
    m_pwdEdit->setText(p.password);
    m_clientEdit->setText(p.clientPath);
    m_charsetCombo->setCurrentText(p.charset);
    m_customTmplEdit->setText(p.customCommandTemplate);
    m_table->selectRow(m_currentRow);
    m_loadingUi = false;
    updateEngineFieldHints();
}

void DbProfilesDialog::saveCurrentEditor()
{
    if (m_currentRow < 0 || m_currentRow >= m_profiles.size())
        return;
    dep::DbConnectionProfile &p = m_profiles[m_currentRow];
    p.name = m_nameEdit->text().trimmed().isEmpty() ? QStringLiteral("未命名数据源") : m_nameEdit->text().trimmed();
    p.engine = static_cast<dep::DbEngineType>(m_engineCombo->currentData().toInt());
    p.host = m_hostEdit->text().trimmed();
    p.port = m_portSpin->value();
    p.database = m_dbEdit->text().trimmed();
    p.username = m_userEdit->text().trimmed();
    p.password = m_pwdEdit->text();
    p.clientPath = m_clientEdit->text().trimmed();
    p.charset = m_charsetCombo->currentText().trimmed();
    p.customCommandTemplate = m_customTmplEdit->text().trimmed();
    rebuildTable();
}

void DbProfilesDialog::updateEngineFieldHints()
{
    const auto eng = static_cast<dep::DbEngineType>(m_engineCombo->currentData().toInt());
    const bool isSqlite = (eng == dep::DbEngineType::Sqlite3);
    const bool isCustom = (eng == dep::DbEngineType::CustomCli);
    m_hostEdit->setEnabled(!isSqlite);
    m_portSpin->setEnabled(!isSqlite);
    m_userEdit->setEnabled(!isSqlite);
    m_pwdEdit->setEnabled(!isSqlite);
    m_customTmplEdit->setEnabled(isCustom);
    if (eng == dep::DbEngineType::DamengDisql && m_portSpin->value() == 54321)
        m_portSpin->setValue(5236);
    else if (eng == dep::DbEngineType::KingbaseKsql && m_portSpin->value() == 5236)
        m_portSpin->setValue(54321);
}

void DbProfilesDialog::testCurrentProfile()
{
    saveCurrentEditor();
    if (m_currentRow < 0 || m_currentRow >= m_profiles.size())
        return;
    QString msg;
    const bool ok = dep::testDbConnection(m_profiles.at(m_currentRow), m_planVars, &msg);
    if (ok)
        QMessageBox::information(this, QStringLiteral("连接测试通过"), msg);
    else
        QMessageBox::warning(this, QStringLiteral("连接测试失败"), msg);
}

QVector<dep::DbConnectionProfile> DbProfilesDialog::profiles() const
{
    return m_profiles;
}

// ============================================================================
// SqlStepConfigDialog
// ============================================================================

SqlStepConfigDialog::SqlStepConfigDialog(const dep::DeployStep &step,
                                         const QString &lastExtractDir,
                                         const QVector<dep::PlanVariable> &planVars,
                                         QWidget *parent)
    : QDialog(parent)
    , m_lastExtractDir(lastExtractDir)
    , m_planVars(planVars)
{
    setWindowTitle(QStringLiteral("数据库 SQL / Shell 脚本清单编排"));
    resize(920, 580);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(10, 10, 10, 10);
    root->setSpacing(6);

    root->addWidget(ui::makeLabel(
        QStringLiteral("支持单个或多个 .sql / .sh（含内部调用 disql 的脚本）按序执行；点击“扫描目录导入”可自动按自然版本号排序（如 V1.0.2 < V1.0.10）并标记高危语句。"),
        "hint"));

    auto *toolRow = new QHBoxLayout;
    QPushButton *addFileBtn = ui::makeActionButton(QStringLiteral("添加脚本文件"), QStringLiteral("add"));
    QPushButton *scanDirBtn = ui::makeActionButton(QStringLiteral("扫描目录导入 (自然排序)"), QStringLiteral("folder"));
    QPushButton *upBtn = new QPushButton(QStringLiteral("上移"));
    QPushButton *downBtn = new QPushButton(QStringLiteral("下移"));
    QPushButton *delBtn = ui::makeActionButton(QStringLiteral("删除选中"), QStringLiteral("delete"));
    QPushButton *previewBtn = ui::makeActionButton(QStringLiteral("查看脚本内容"), QStringLiteral("search"));
    toolRow->addWidget(addFileBtn);
    toolRow->addWidget(scanDirBtn);
    toolRow->addWidget(upBtn);
    toolRow->addWidget(downBtn);
    toolRow->addWidget(delBtn);
    toolRow->addStretch(1);
    toolRow->addWidget(previewBtn);
    root->addLayout(toolRow);

    m_table = new FrozenColumnTableWidget(2);
    ui::configureDataTable(m_table,
                           {QStringLiteral("启用"),
                            QStringLiteral("脚本路径（支持 ${EXTRACT_DIR} / ${VAR}）"),
                            QStringLiteral("编码"),
                            QStringLiteral("高危风险扫描"),
                            QStringLiteral("备注")});
    m_table->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    m_table->setColumnWidth(0, 48);
    m_table->setColumnWidth(1, 360);
    m_table->setColumnWidth(2, 85);
    m_table->setColumnWidth(3, 210);
    m_table->setColumnWidth(4, 170);
    m_table->syncFrozenColumns();
    root->addWidget(m_table, 1);

    for (const dep::SqlScriptItem &si : step.sqlScripts)
        appendScriptRow(si);

    auto *optGrid = new QGridLayout;
    optGrid->setHorizontalSpacing(8);
    optGrid->setVerticalSpacing(5);

    m_stopOnErrorCheck = new QCheckBox(QStringLiteral("多脚本遇错即停（推荐）"));
    m_stopOnErrorCheck->setChecked(step.sqlStopOnError);
    m_expandVarsCheck = new QCheckBox(QStringLiteral("执行前替换 SQL 内的 ${VAR} 方案变量"));
    m_expandVarsCheck->setChecked(step.sqlExpandVars);

    m_shellArgsEdit = new QLineEdit(step.shellArgs);
    m_shellArgsEdit->setPlaceholderText(QStringLiteral("可选：Shell 脚本附加参数（支持 ${VAR}），.sh 执行时自动注入 DB_HOST/DB_USER/DB_PWD/DM_HOME"));

    m_rollbackEdit = new QLineEdit(step.sqlRollbackScript);
    m_rollbackEdit->setPlaceholderText(QStringLiteral("可选：配对回退脚本（.sql 或 .sh），单步/全部回退时自动执行"));
    QPushButton *browseRbBtn = new QPushButton(QStringLiteral("浏览"));

    m_verifyQueryEdit = new QLineEdit(step.sqlVerifyQuery);
    m_verifyQueryEdit->setPlaceholderText(QStringLiteral("可选：执行后校验 SQL（如 SELECT COUNT(*) FROM t_nodes WHERE host='${NODE_HOST}';）"));
    m_verifyExpectedEdit = new QLineEdit(step.sqlVerifyExpected);
    m_verifyExpectedEdit->setPlaceholderText(QStringLiteral("预期值（如 1）"));

    optGrid->addWidget(m_stopOnErrorCheck, 0, 0, 1, 2);
    optGrid->addWidget(m_expandVarsCheck, 0, 2, 1, 2);

    optGrid->addWidget(ui::makeLabel(QStringLiteral("Shell 参数:"), "fieldLabel"), 1, 0);
    optGrid->addWidget(m_shellArgsEdit, 1, 1, 1, 3);

    optGrid->addWidget(ui::makeLabel(QStringLiteral("配对回退脚本:"), "fieldLabel"), 2, 0);
    auto *rbRow = new QHBoxLayout;
    rbRow->setContentsMargins(0, 0, 0, 0);
    rbRow->setSpacing(4);
    rbRow->addWidget(m_rollbackEdit, 1);
    rbRow->addWidget(browseRbBtn);
    optGrid->addLayout(rbRow, 2, 1, 1, 3);

    optGrid->addWidget(ui::makeLabel(QStringLiteral("校验断言 SQL:"), "fieldLabel"), 3, 0);
    optGrid->addWidget(m_verifyQueryEdit, 3, 1);
    optGrid->addWidget(ui::makeLabel(QStringLiteral("预期结果:"), "fieldLabel"), 3, 2);
    optGrid->addWidget(m_verifyExpectedEdit, 3, 3);
    optGrid->setColumnStretch(1, 3);
    optGrid->setColumnStretch(3, 1);
    root->addLayout(optGrid);

    auto *btnRow = new QHBoxLayout;
    btnRow->addStretch(1);
    QPushButton *cancelBtn = new QPushButton(QStringLiteral("取消"));
    QPushButton *okBtn = ui::makeActionButton(QStringLiteral("确定保存脚本清单"), QStringLiteral("save"));
    btnRow->addWidget(cancelBtn);
    btnRow->addWidget(okBtn);
    root->addLayout(btnRow);

    connect(addFileBtn, &QPushButton::clicked, this, &SqlStepConfigDialog::addScriptFiles);
    connect(scanDirBtn, &QPushButton::clicked, this, &SqlStepConfigDialog::scanScriptDir);
    connect(upBtn, &QPushButton::clicked, this, [this]() { moveRow(-1); });
    connect(downBtn, &QPushButton::clicked, this, [this]() { moveRow(1); });
    connect(delBtn, &QPushButton::clicked, this, [this]() {
        const int r = m_table->currentRow();
        if (r >= 0)
            m_table->removeRow(r);
    });
    connect(previewBtn, &QPushButton::clicked, this, &SqlStepConfigDialog::previewSelectedScript);
    connect(browseRbBtn, &QPushButton::clicked, this, [this]() {
        const QString p = QFileDialog::getOpenFileName(
            this, QStringLiteral("选择配对回退脚本"), m_rollbackEdit->text(),
            QStringLiteral("SQL/Shell 脚本 (*.sql *.sh);;所有文件 (*)"));
        if (!p.isEmpty())
            m_rollbackEdit->setText(p);
    });
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    connect(okBtn, &QPushButton::clicked, this, &QDialog::accept);
}

void SqlStepConfigDialog::appendScriptRow(const dep::SqlScriptItem &item)
{
    const Theme &theme = Theme::workbench();
    const int row = m_table->rowCount();
    m_table->insertRow(row);
    m_table->setRowHeight(row, 26);

    auto *enIt = new QTableWidgetItem;
    enIt->setCheckState(item.enabled ? Qt::Checked : Qt::Unchecked);
    enIt->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    m_table->setItem(row, 0, enIt);

    auto *pathIt = new QTableWidgetItem(item.path);
    pathIt->setToolTip(item.path);
    m_table->setItem(row, 1, pathIt);

    m_table->setItem(row, 2, new QTableWidgetItem(item.encoding.isEmpty() ? QStringLiteral("自动") : item.encoding));

    const QString resolved = dep::resolveStepPath(item.path, m_lastExtractDir, m_planVars);
    const QStringList risks = QFileInfo::exists(resolved) ? dep::scanSqlRiskWarnings(resolved) : QStringList{};
    auto *riskIt = new QTableWidgetItem(risks.isEmpty() ? QStringLiteral("正常") : risks.join(QStringLiteral("；")));
    riskIt->setFlags(riskIt->flags() & ~Qt::ItemIsEditable);
    riskIt->setForeground(QBrush(risks.isEmpty() ? theme.statusSuccess : theme.danger));
    riskIt->setToolTip(riskIt->text());
    m_table->setItem(row, 3, riskIt);

    m_table->setItem(row, 4, new QTableWidgetItem(item.note));
}

void SqlStepConfigDialog::addScriptFiles()
{
    const QStringList files = QFileDialog::getOpenFileNames(
        this, QStringLiteral("选择 SQL 或 Shell 脚本（可多选）"), m_lastExtractDir,
        QStringLiteral("SQL 与 Shell 脚本 (*.sql *.sh);;SQL 脚本 (*.sql);;Shell 脚本 (*.sh);;所有文件 (*)"));
    for (const QString &f : dep::naturalSortStrings(files)) {
        dep::SqlScriptItem si;
        si.enabled = true;
        si.path = f;
        appendScriptRow(si);
    }
}

void SqlStepConfigDialog::scanScriptDir()
{
    const QString dir = QFileDialog::getExistingDirectory(
        this, QStringLiteral("选择包含批量 .sql / .sh 的目录"), m_lastExtractDir);
    if (dir.isEmpty())
        return;
    const QStringList files = dep::scanSqlDirectory(dir, true, true);
    if (files.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("扫描目录"), QStringLiteral("该目录下未找到 .sql 或 .sh 文件。"));
        return;
    }
    for (const QString &f : files) {
        dep::SqlScriptItem si;
        si.enabled = true;
        si.path = f;
        appendScriptRow(si);
    }
}

void SqlStepConfigDialog::moveRow(int delta)
{
    const int r = m_table->currentRow();
    const int dst = r + delta;
    if (r < 0 || dst < 0 || dst >= m_table->rowCount())
        return;
    QVector<dep::SqlScriptItem> list = sqlScripts();
    std::swap(list[r], list[dst]);
    m_table->setRowCount(0);
    for (const dep::SqlScriptItem &si : list)
        appendScriptRow(si);
    m_table->selectRow(dst);
}

void SqlStepConfigDialog::previewSelectedScript()
{
    const int r = m_table->currentRow();
    if (r < 0 || !m_table->item(r, 1))
        return;
    const QString resolved = dep::resolveStepPath(m_table->item(r, 1)->text(), m_lastExtractDir, m_planVars);
    QFile f(resolved);
    if (!f.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, QStringLiteral("无法打开脚本"), QStringLiteral("文件不存在或无权限读取：%1").arg(resolved));
        return;
    }
    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("脚本预览 - %1").arg(QFileInfo(resolved).fileName()));
    dlg.resize(760, 480);
    auto *lay = new QVBoxLayout(&dlg);
    auto *ed = new QPlainTextEdit;
    ed->setReadOnly(true);
    ed->setPlainText(QString::fromUtf8(f.read(512 * 1024)));
    lay->addWidget(ed);
    dlg.exec();
}

QVector<dep::SqlScriptItem> SqlStepConfigDialog::sqlScripts() const
{
    QVector<dep::SqlScriptItem> out;
    for (int r = 0; r < m_table->rowCount(); ++r) {
        dep::SqlScriptItem si;
        if (QTableWidgetItem *it = m_table->item(r, 0))
            si.enabled = (it->checkState() == Qt::Checked);
        if (QTableWidgetItem *it = m_table->item(r, 1))
            si.path = it->text().trimmed();
        if (QTableWidgetItem *it = m_table->item(r, 2)) {
            const QString enc = it->text().trimmed();
            si.encoding = (enc == QStringLiteral("自动")) ? QString() : enc;
        }
        if (QTableWidgetItem *it = m_table->item(r, 4))
            si.note = it->text();
        if (!si.path.isEmpty())
            out.append(si);
    }
    return out;
}

bool SqlStepConfigDialog::sqlExpandVars() const { return m_expandVarsCheck->isChecked(); }
bool SqlStepConfigDialog::sqlStopOnError() const { return m_stopOnErrorCheck->isChecked(); }
QString SqlStepConfigDialog::sqlRollbackScript() const { return m_rollbackEdit->text().trimmed(); }
QString SqlStepConfigDialog::sqlVerifyQuery() const { return m_verifyQueryEdit->text().trimmed(); }
QString SqlStepConfigDialog::sqlVerifyExpected() const { return m_verifyExpectedEdit->text().trimmed(); }
QString SqlStepConfigDialog::shellArgs() const { return m_shellArgsEdit->text().trimmed(); }

} // namespace tw
