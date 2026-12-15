#include "tools/deploy/config_rules_dialog.h"

#include "shell/frozen_views.h"
#include "shell/page_chrome.h"
#include "shell/theme.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QSet>
#include <QSpinBox>
#include <QSplitter>
#include <QTableWidgetItem>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextEdit>
#include <QTextStream>
#include <QVBoxLayout>

namespace tw {
namespace {

QPlainTextEdit *makePreviewEditor(const QString &text, const QSet<int> &highlightLines, const QColor &bgCol)
{
    auto *ed = new QPlainTextEdit;
    ed->setReadOnly(true);
    ed->setPlainText(text);
    QFont mono = ed->font();
    mono.setFamily(QStringLiteral("DejaVu Sans Mono"));
    mono.setStyleHint(QFont::Monospace);
    mono.setPixelSize(12);
    ed->setFont(mono);

    QList<QTextEdit::ExtraSelection> sels;
    for (int ln : highlightLines) {
        const QTextBlock blk = ed->document()->findBlockByNumber(ln);
        if (!blk.isValid())
            continue;
        QTextEdit::ExtraSelection sel;
        sel.format.setBackground(bgCol);
        sel.format.setProperty(QTextFormat::FullWidthSelection, true);
        sel.cursor = QTextCursor(blk);
        sels.append(sel);
    }
    ed->setExtraSelections(sels);
    return ed;
}

QString normalizeCommentForDisplay(const QString &raw)
{
    const QString t = raw.trimmed();
    if (t.isEmpty())
        return {};
    if (t.startsWith(QLatin1Char('#')) || t.startsWith(QLatin1Char(';')) || t.startsWith(QStringLiteral("//")))
        return t;
    return QStringLiteral("# ") + t;
}

} // namespace

// ============================================================================
// ConfigRulesDialog
// ============================================================================

ConfigRulesDialog::ConfigRulesDialog(const QString &targetFilePath,
                                     const QVector<dep::ConfigModifyRule> &rules,
                                     const QString &lastExtractDir,
                                     const QVector<dep::PlanVariable> &planVars,
                                     QWidget *parent,
                                     const QString &runAsUser,
                                     const QString &runAsPassword,
                                     const QString &fileEncoding)
    : QDialog(parent)
    , m_targetFilePath(targetFilePath)
    , m_lastExtractDir(lastExtractDir)
    , m_planVars(planVars)
    , m_runAsUser(runAsUser)
    , m_runAsPassword(runAsPassword)
    , m_fileEncoding(fileEncoding)
    , m_rules(rules)
{
    setWindowTitle(QStringLiteral("配置修改规则清单（支持 /etc/hosts TAB 映射、动态表单与插入注释行）"));
    resize(980, 620);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(10, 10, 10, 10);
    root->setSpacing(6);

    QLabel *targetLbl = ui::makeLabel(
        QStringLiteral("目标配置文件：%1（支持 INI / Key=Value / Hosts(IP<TAB>主机名) / 文本正则 / 插入注释行，目标值支持 ${VAR} 共享变量）")
            .arg(targetFilePath.isEmpty() ? QStringLiteral("（尚未填写）") : targetFilePath),
        "code");
    targetLbl->setWordWrap(false);
    root->addWidget(targetLbl);

    // ---- 顶部工具栏 ----
    auto *toolRow = new QHBoxLayout;
    toolRow->setContentsMargins(0, 0, 0, 0);
    toolRow->setSpacing(6);
    QPushButton *addCommentBtn = ui::makeActionButton(QStringLiteral("插入注释行"), QStringLiteral("add"));
    addCommentBtn->setToolTip(QStringLiteral("快速新增一条独立注释行规则（幂等不重复插入）"));
    QPushButton *readBtn = ui::makeActionButton(QStringLiteral("从原文件读取键"), QStringLiteral("search"));
    readBtn->setToolTip(QStringLiteral("自动识别 INI / Key=Value / /etc/hosts 现有项并点选导入"));
    QPushButton *upBtn = new QPushButton(QStringLiteral("上移"));
    QPushButton *downBtn = new QPushButton(QStringLiteral("下移"));
    QPushButton *delBtn = ui::makeActionButton(QStringLiteral("删除选中"), QStringLiteral("delete"));
    QPushButton *impCsvBtn = new QPushButton(QStringLiteral("导入 CSV"));
    QPushButton *expCsvBtn = new QPushButton(QStringLiteral("导出 CSV"));
    m_csvEncodingCombo = new QComboBox;
    m_csvEncodingCombo->addItem(QStringLiteral("CSV: 自动(UTF-8/GBK)"), QString());
    m_csvEncodingCombo->addItem(QStringLiteral("CSV: UTF-8"), QStringLiteral("UTF-8"));
    m_csvEncodingCombo->addItem(QStringLiteral("CSV: UTF-8 BOM (Excel)"), QStringLiteral("UTF-8-BOM"));
    m_csvEncodingCombo->addItem(QStringLiteral("CSV: GB18030 / GBK"), QStringLiteral("GB18030"));
    m_csvEncodingCombo->setToolTip(QStringLiteral("指定导入/导出 CSV 规则清单时的字符编码（兼容 Windows Excel/WPS 的 GBK 与 UTF-8 BOM）"));
    QPushButton *batchTplBtn = ui::makeActionButton(QStringLiteral("批量模板表单"), QStringLiteral("add"));
    batchTplBtn->setToolTip(QStringLiteral("填写 A 列清单数据与固定/自增序号模板，一键按序生成多段配置（如节点表 + NODE__NO_NAME）"));
    QPushButton *diffBtn = ui::makeActionButton(QStringLiteral("预览修改差异 (Diff)"), QStringLiteral("compare"));
    toolRow->addWidget(addCommentBtn);
    toolRow->addWidget(batchTplBtn);
    toolRow->addWidget(readBtn);
    toolRow->addWidget(upBtn);
    toolRow->addWidget(downBtn);
    toolRow->addWidget(delBtn);
    toolRow->addSpacing(6);
    toolRow->addWidget(m_csvEncodingCombo);
    toolRow->addWidget(impCsvBtn);
    toolRow->addWidget(expCsvBtn);
    toolRow->addStretch(1);
    toolRow->addWidget(diffBtn);
    root->addLayout(toolRow);

    // ---- 上方规则总览表 ----
    m_table = new FrozenColumnTableWidget(2);
    ui::configureDataTable(m_table,
                           {QStringLiteral("启用"),
                            QStringLiteral("格式"),
                            QStringLiteral("动作"),
                            QStringLiteral("节 / 分隔符 / 模式"),
                            QStringLiteral("键名 / 主机名"),
                            QStringLiteral("目标值 / IP / 注释"),
                            QStringLiteral("上方注释行"),
                            QStringLiteral("备注")});
    m_table->setColumnWidth(0, 46);
    m_table->setColumnWidth(1, 120);
    m_table->setColumnWidth(2, 92);
    m_table->setColumnWidth(3, 130);
    m_table->setColumnWidth(4, 140);
    m_table->setColumnWidth(5, 175);
    m_table->setColumnWidth(6, 150);
    m_table->setColumnWidth(7, 110);
    m_table->syncFrozenColumns();
    root->addWidget(m_table, 1);

    // ---- 下方结构化规则编辑表单 ----
    QFrame *formCard = ui::makeCard();
    auto *grid = new QGridLayout(formCard);
    grid->setContentsMargins(10, 8, 10, 8);
    grid->setHorizontalSpacing(8);
    grid->setVerticalSpacing(5);

    auto makeFieldLbl = [](const QString &t) {
        QLabel *l = ui::makeLabel(t, "fieldLabel");
        l->setWordWrap(false);
        return l;
    };

    m_formatCombo = new QComboBox;
    m_formatCombo->addItem(dep::configFormatName(dep::ConfigFileFormat::Ini), static_cast<int>(dep::ConfigFileFormat::Ini));
    m_formatCombo->addItem(dep::configFormatName(dep::ConfigFileFormat::KeyValue), static_cast<int>(dep::ConfigFileFormat::KeyValue));
    m_formatCombo->addItem(dep::configFormatName(dep::ConfigFileFormat::HostsMapping), static_cast<int>(dep::ConfigFileFormat::HostsMapping));
    m_formatCombo->addItem(dep::configFormatName(dep::ConfigFileFormat::Xml), static_cast<int>(dep::ConfigFileFormat::Xml));
    m_formatCombo->addItem(dep::configFormatName(dep::ConfigFileFormat::BatchTemplate), static_cast<int>(dep::ConfigFileFormat::BatchTemplate));
    m_formatCombo->addItem(dep::configFormatName(dep::ConfigFileFormat::TextReplace), static_cast<int>(dep::ConfigFileFormat::TextReplace));
    m_formatCombo->addItem(dep::configFormatName(dep::ConfigFileFormat::RegexReplace), static_cast<int>(dep::ConfigFileFormat::RegexReplace));

    // 按目标文件名自动预选合适格式（hosts -> HostsMapping，*.xml -> Xml）
    if (QFileInfo(targetFilePath).fileName().compare(QStringLiteral("hosts"), Qt::CaseInsensitive) == 0) {
        const int hIdx = m_formatCombo->findData(static_cast<int>(dep::ConfigFileFormat::HostsMapping));
        if (hIdx >= 0)
            m_formatCombo->setCurrentIndex(hIdx);
    } else if (targetFilePath.trimmed().toLower().endsWith(QStringLiteral(".xml"))) {
        const int xIdx = m_formatCombo->findData(static_cast<int>(dep::ConfigFileFormat::Xml));
        if (xIdx >= 0)
            m_formatCombo->setCurrentIndex(xIdx);
    }

    m_actionCombo = new QComboBox;
    m_actionCombo->addItem(dep::configActionName(dep::ConfigModifyAction::SetOrAdd), static_cast<int>(dep::ConfigModifyAction::SetOrAdd));
    m_actionCombo->addItem(dep::configActionName(dep::ConfigModifyAction::UpdateOnly), static_cast<int>(dep::ConfigModifyAction::UpdateOnly));
    m_actionCombo->addItem(dep::configActionName(dep::ConfigModifyAction::DeleteKey), static_cast<int>(dep::ConfigModifyAction::DeleteKey));
    m_actionCombo->addItem(dep::configActionName(dep::ConfigModifyAction::InsertComment), static_cast<int>(dep::ConfigModifyAction::InsertComment));

    m_enabledCheck = new QCheckBox(QStringLiteral("启用此规则"));
    m_enabledCheck->setChecked(true);

    m_secLabel = makeFieldLbl(QStringLiteral("节 [Section]:"));
    m_secEdit = new QLineEdit;
    m_keyLabel = makeFieldLbl(QStringLiteral("键名 (Key):"));
    m_keyEdit = new QLineEdit;
    m_valLabel = makeFieldLbl(QStringLiteral("目标值:"));
    m_valEdit = new QLineEdit;

    QPushButton *insertVarBtn = ui::makeActionButton(QStringLiteral("插入变量"), QStringLiteral("settings"));
    insertVarBtn->setToolTip(QStringLiteral("插入方案级共享变量 ${VAR}，保证多个配置文件值强一致"));
    auto *varMenu = new QMenu(insertVarBtn);
    if (m_planVars.isEmpty()) {
        QAction *emptyAct = varMenu->addAction(QStringLiteral("（当前方案暂无环境变量，请先在方案栏点击“环境变量”添加）"));
        emptyAct->setEnabled(false);
    } else {
        for (const dep::PlanVariable &v : m_planVars) {
            if (v.key.trimmed().isEmpty())
                continue;
            const QString token = QStringLiteral("${%1}").arg(v.key.trimmed());
            const QString label = v.note.isEmpty()
                ? QStringLiteral("%1  =  %2").arg(token, v.value)
                : QStringLiteral("%1  =  %2  (%3)").arg(token, v.value, v.note);
            varMenu->addAction(label, this, [this, token]() {
                m_valEdit->insert(token);
                m_valEdit->setFocus();
            });
        }
    }
    insertVarBtn->setMenu(varMenu);

    m_commentLabel = makeFieldLbl(QStringLiteral("上方注释行:"));
    m_commentEdit = new QLineEdit;
    m_commentEdit->setPlaceholderText(QStringLiteral("可选：在新增/修改项上方自动插入注释行（如：2026平台节点映射，不写 # 自动补齐）"));
    m_noteEdit = new QLineEdit;
    m_noteEdit->setPlaceholderText(QStringLiteral("可选备注说明"));

    m_rulePreviewLbl = ui::makeLabel(QStringLiteral("落盘预览：—"), "code");
    m_rulePreviewLbl->setWordWrap(false);
    m_rulePreviewLbl->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_rulePreviewLbl->setMinimumWidth(0);

    QPushButton *applyRowBtn = ui::makeActionButton(QStringLiteral("更新选中行"), QStringLiteral("save"));
    QPushButton *addFormBtn = ui::makeActionButton(QStringLiteral("按表单新增规则"), QStringLiteral("add"));

    grid->addWidget(makeFieldLbl(QStringLiteral("配置格式:")), 0, 0);
    grid->addWidget(m_formatCombo, 0, 1);
    grid->addWidget(makeFieldLbl(QStringLiteral("修改动作:")), 0, 2);
    grid->addWidget(m_actionCombo, 0, 3);
    grid->addWidget(m_enabledCheck, 0, 4, 1, 2);

    grid->addWidget(m_secLabel, 1, 0);
    grid->addWidget(m_secEdit, 1, 1);
    grid->addWidget(m_keyLabel, 1, 2);
    grid->addWidget(m_keyEdit, 1, 3, 1, 3);

    grid->addWidget(m_valLabel, 2, 0);
    grid->addWidget(m_valEdit, 2, 1, 1, 4);
    grid->addWidget(insertVarBtn, 2, 5);

    grid->addWidget(m_commentLabel, 3, 0);
    grid->addWidget(m_commentEdit, 3, 1, 1, 3);
    grid->addWidget(makeFieldLbl(QStringLiteral("备注:")), 3, 4);
    grid->addWidget(m_noteEdit, 3, 5);

    grid->addWidget(m_rulePreviewLbl, 4, 0, 1, 4);
    auto *formBtns = new QHBoxLayout;
    formBtns->setContentsMargins(0, 0, 0, 0);
    formBtns->setSpacing(6);
    formBtns->addWidget(applyRowBtn);
    formBtns->addWidget(addFormBtn);
    grid->addLayout(formBtns, 4, 4, 1, 2);
    grid->setColumnStretch(1, 2);
    grid->setColumnStretch(3, 2);
    root->addWidget(formCard);

    // ---- 底部确定/取消按钮 ----
    auto *btnRow = new QHBoxLayout;
    btnRow->addStretch(1);
    QPushButton *cancelBtn = new QPushButton(QStringLiteral("取消"));
    QPushButton *okBtn = ui::makeActionButton(QStringLiteral("确定保存规则清单"), QStringLiteral("save"));
    btnRow->addWidget(cancelBtn);
    btnRow->addWidget(okBtn);
    root->addLayout(btnRow);

    // ---- 信号连接 ----
    connect(addCommentBtn, &QPushButton::clicked, this, &ConfigRulesDialog::addQuickCommentRule);
    connect(batchTplBtn, &QPushButton::clicked, this, &ConfigRulesDialog::openBatchTemplateWizard);
    connect(readBtn, &QPushButton::clicked, this, &ConfigRulesDialog::importKeysFromTargetFile);
    connect(upBtn, &QPushButton::clicked, this, [this]() { moveCurrentRow(-1); });
    connect(downBtn, &QPushButton::clicked, this, [this]() { moveCurrentRow(1); });
    connect(delBtn, &QPushButton::clicked, this, [this]() {
        if (m_currentRow >= 0 && m_currentRow < m_rules.size()) {
            m_rules.removeAt(m_currentRow);
            m_currentRow = qMin(m_currentRow, m_rules.size() - 1);
            rebuildTable();
            loadRuleIntoForm(m_currentRow);
        }
    });
    connect(impCsvBtn, &QPushButton::clicked, this, &ConfigRulesDialog::importCsv);
    connect(expCsvBtn, &QPushButton::clicked, this, &ConfigRulesDialog::exportCsv);
    connect(diffBtn, &QPushButton::clicked, this, &ConfigRulesDialog::previewDiff);
    connect(m_table, &QTableWidget::currentCellChanged, this, [this](int row, int, int, int) {
        if (!m_loadingUi && row >= 0)
            loadRuleIntoForm(row);
    });
    connect(m_formatCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        updateFormFieldLabels();
        updateRulePreview();
    });
    connect(m_actionCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        updateFormFieldLabels();
        updateRulePreview();
    });
    for (QLineEdit *ed : {m_secEdit, m_keyEdit, m_valEdit, m_commentEdit})
        connect(ed, &QLineEdit::textChanged, this, [this](const QString &) { updateRulePreview(); });
    connect(applyRowBtn, &QPushButton::clicked, this, &ConfigRulesDialog::applyFormToCurrentRow);
    connect(addFormBtn, &QPushButton::clicked, this, &ConfigRulesDialog::addRuleFromForm);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    connect(okBtn, &QPushButton::clicked, this, &QDialog::accept);

    rebuildTable();
    if (!m_rules.isEmpty())
        loadRuleIntoForm(0);
    else
        updateFormFieldLabels();
    updateRulePreview();
}

void ConfigRulesDialog::rebuildTable()
{
    m_loadingUi = true;
    m_table->setRowCount(0);
    for (int i = 0; i < m_rules.size(); ++i) {
        const dep::ConfigModifyRule &r = m_rules.at(i);
        m_table->insertRow(i);
        m_table->setRowHeight(i, 26);

        auto *enIt = new QTableWidgetItem(r.enabled ? QStringLiteral("启用") : QStringLiteral("禁用"));
        enIt->setTextAlignment(Qt::AlignCenter);
        m_table->setItem(i, 0, enIt);

        m_table->setItem(i, 1, new QTableWidgetItem(dep::configFormatName(r.format)));
        m_table->setItem(i, 2, new QTableWidgetItem(dep::configActionName(r.action)));

        QString secDisplay = r.section;
        if (r.format == dep::ConfigFileFormat::HostsMapping)
            secDisplay = (r.section == QStringLiteral(" ")) ? QStringLiteral("空格") : QStringLiteral("TAB (\\t)");
        m_table->setItem(i, 3, new QTableWidgetItem(secDisplay));
        m_table->setItem(i, 4, new QTableWidgetItem(r.key));
        m_table->setItem(i, 5, new QTableWidgetItem(r.value));
        m_table->setItem(i, 6, new QTableWidgetItem(r.comment));
        m_table->setItem(i, 7, new QTableWidgetItem(r.note));
    }
    if (m_currentRow >= 0 && m_currentRow < m_table->rowCount())
        m_table->selectRow(m_currentRow);
    m_loadingUi = false;
}

void ConfigRulesDialog::loadRuleIntoForm(int row)
{
    m_currentRow = (row >= 0 && row < m_rules.size()) ? row : -1;
    m_loadingUi = true;
    if (m_currentRow < 0) {
        m_loadingUi = false;
        updateFormFieldLabels();
        updateRulePreview();
        return;
    }
    const dep::ConfigModifyRule &r = m_rules.at(m_currentRow);
    const int fIdx = m_formatCombo->findData(static_cast<int>(r.format));
    if (fIdx >= 0)
        m_formatCombo->setCurrentIndex(fIdx);
    const int aIdx = m_actionCombo->findData(static_cast<int>(r.action));
    if (aIdx >= 0)
        m_actionCombo->setCurrentIndex(aIdx);
    m_enabledCheck->setChecked(r.enabled);
    m_secEdit->setText(r.section);
    m_keyEdit->setText(r.key);
    m_valEdit->setText(r.value);
    m_commentEdit->setText(r.comment);
    m_noteEdit->setText(r.note);
    m_table->selectRow(m_currentRow);
    m_loadingUi = false;
    updateFormFieldLabels();
    updateRulePreview();
}

dep::ConfigModifyRule ConfigRulesDialog::ruleFromForm() const
{
    dep::ConfigModifyRule r;
    r.enabled = m_enabledCheck->isChecked();
    r.format = static_cast<dep::ConfigFileFormat>(m_formatCombo->currentData().toInt());
    r.action = static_cast<dep::ConfigModifyAction>(m_actionCombo->currentData().toInt());
    r.section = m_secEdit->text();
    if (r.format != dep::ConfigFileFormat::HostsMapping)
        r.section = r.section.trimmed();
    r.key = m_keyEdit->text().trimmed();
    r.value = m_valEdit->text();
    r.comment = m_commentEdit->text().trimmed();
    r.note = m_noteEdit->text().trimmed();
    return r;
}

void ConfigRulesDialog::applyFormToCurrentRow()
{
    if (m_currentRow < 0 || m_currentRow >= m_rules.size()) {
        addRuleFromForm();
        return;
    }
    m_rules[m_currentRow] = ruleFromForm();
    rebuildTable();
}

void ConfigRulesDialog::addRuleFromForm()
{
    m_rules.append(ruleFromForm());
    m_currentRow = m_rules.size() - 1;
    rebuildTable();
    loadRuleIntoForm(m_currentRow);
}

void ConfigRulesDialog::addQuickCommentRule()
{
    dep::ConfigModifyRule r;
    r.enabled = true;
    r.format = static_cast<dep::ConfigFileFormat>(m_formatCombo->currentData().toInt());
    r.action = dep::ConfigModifyAction::InsertComment;
    r.value = QStringLiteral("# 平台部署自动配置段");
    m_rules.append(r);
    m_currentRow = m_rules.size() - 1;
    rebuildTable();
    loadRuleIntoForm(m_currentRow);
    m_valEdit->setFocus();
    m_valEdit->selectAll();
}

void ConfigRulesDialog::openBatchTemplateWizard()
{
    const bool editCurrent = (m_currentRow >= 0 && m_currentRow < m_rules.size()
                              && m_rules.at(m_currentRow).format == dep::ConfigFileFormat::BatchTemplate);
    dep::ConfigModifyRule initRule;
    if (editCurrent) {
        initRule = m_rules.at(m_currentRow);
    } else {
        initRule.enabled = true;
        initRule.format = dep::ConfigFileFormat::BatchTemplate;
        initRule.action = dep::ConfigModifyAction::SetOrAdd;
        initRule.section = QStringLiteral("start=1;mode=ini_merge");
    }

    BatchTemplateDialog dlg(initRule, m_lastExtractDir, m_planVars, this);
    if (dlg.exec() != QDialog::Accepted)
        return;

    const dep::ConfigModifyRule built = dlg.buildRule();
    if (editCurrent) {
        m_rules[m_currentRow] = built;
    } else {
        m_rules.append(built);
        m_currentRow = m_rules.size() - 1;
    }
    rebuildTable();
    loadRuleIntoForm(m_currentRow);
}

void ConfigRulesDialog::moveCurrentRow(int delta)
{
    const int dst = m_currentRow + delta;
    if (m_currentRow < 0 || dst < 0 || dst >= m_rules.size())
        return;
    std::swap(m_rules[m_currentRow], m_rules[dst]);
    m_currentRow = dst;
    rebuildTable();
    loadRuleIntoForm(m_currentRow);
}

void ConfigRulesDialog::updateFormFieldLabels()
{
    const auto fmt = static_cast<dep::ConfigFileFormat>(m_formatCombo->currentData().toInt());
    const auto act = static_cast<dep::ConfigModifyAction>(m_actionCombo->currentData().toInt());
    const bool isComment = (act == dep::ConfigModifyAction::InsertComment);
    const bool isDelete = (act == dep::ConfigModifyAction::DeleteKey);

    if (isComment) {
        const bool showSec = (fmt == dep::ConfigFileFormat::Ini || fmt == dep::ConfigFileFormat::Xml);
        m_secLabel->setVisible(showSec);
        m_secEdit->setVisible(showSec);
        m_secLabel->setText(fmt == dep::ConfigFileFormat::Xml
                                ? QStringLiteral("插入到父节点路径:")
                                : QStringLiteral("插入到 [Section]:"));
        m_secEdit->setPlaceholderText(fmt == dep::ConfigFileFormat::Xml
                                          ? QStringLiteral("可选：如 Config/Database，留空则插在根层级")
                                          : QStringLiteral("可选：INI 节名，留空则插入到文件末尾"));
        m_keyLabel->setVisible(false);
        m_keyEdit->setVisible(false);
        m_valLabel->setText(QStringLiteral("注释行内容:"));
        m_valEdit->setEnabled(true);
        m_valEdit->setPlaceholderText(fmt == dep::ConfigFileFormat::Xml
                                          ? QStringLiteral("输入 XML 注释内容（自动输出 <!-- 内容 -->）")
                                          : QStringLiteral("输入注释内容（如：# 平台集群节点配置，不写 # 将自动补齐）"));
        m_commentLabel->setVisible(false);
        m_commentEdit->setVisible(false);
        return;
    }

    m_commentLabel->setVisible(!isDelete && (fmt == dep::ConfigFileFormat::Ini
                                             || fmt == dep::ConfigFileFormat::KeyValue
                                             || fmt == dep::ConfigFileFormat::HostsMapping
                                             || fmt == dep::ConfigFileFormat::Xml));
    m_commentEdit->setVisible(m_commentLabel->isVisible());

    if (fmt == dep::ConfigFileFormat::Xml) {
        m_secLabel->setVisible(true);
        m_secEdit->setVisible(true);
        m_secLabel->setText(QStringLiteral("XML 节点路径:"));
        m_secEdit->setPlaceholderText(QStringLiteral("多层路径如 Server/Service/Connector[protocol=\"HTTP/1.1\"] 或 Config/Db/Connection[2]/Host"));
        m_keyLabel->setVisible(true);
        m_keyEdit->setVisible(true);
        m_keyLabel->setText(QStringLiteral("属性名 (可选):"));
        m_keyEdit->setPlaceholderText(QStringLiteral("修改属性填 @port 或 port；修改节点文本内容请留空"));
        m_valLabel->setText(QStringLiteral("目标值:"));
        m_valEdit->setEnabled(!isDelete);
        m_valEdit->setPlaceholderText(QStringLiteral("输入节点文本或属性目标值，支持 ${VAR} 共享变量"));
    } else if (fmt == dep::ConfigFileFormat::BatchTemplate) {
        m_secLabel->setVisible(true);
        m_secEdit->setVisible(true);
        m_secLabel->setText(QStringLiteral("序号与模式:"));
        m_secEdit->setPlaceholderText(QStringLiteral("例如：start=1;mode=ini_merge（推荐点击上方“批量模板表单”可视化编辑）"));
        m_keyLabel->setVisible(true);
        m_keyEdit->setVisible(true);
        m_keyLabel->setText(QStringLiteral("A 列清单:"));
        m_keyEdit->setPlaceholderText(QStringLiteral("用分号或逗号分隔，例如：name_a;name_b;name_c"));
        m_valLabel->setText(QStringLiteral("B 列模板:"));
        m_valEdit->setEnabled(true);
        m_valEdit->setPlaceholderText(QStringLiteral("支持 {ITEM} / {INDEX} / {COL2}，换行用 \\n 或点上方“批量模板表单”多行编辑"));
    } else if (fmt == dep::ConfigFileFormat::HostsMapping) {
        m_secLabel->setVisible(true);
        m_secEdit->setVisible(true);
        m_secLabel->setText(QStringLiteral("分隔符:"));
        m_secEdit->setPlaceholderText(QStringLiteral("留空默认 TAB 键 (\\t)；填单个空格表示空格分隔"));
        m_keyLabel->setVisible(true);
        m_keyEdit->setVisible(true);
        m_keyLabel->setText(QStringLiteral("主机名 (右侧):"));
        m_keyEdit->setPlaceholderText(QStringLiteral("例如：klmy1-dd3 或 db-master"));
        m_valLabel->setText(QStringLiteral("IP 地址 (左侧):"));
        m_valEdit->setEnabled(!isDelete);
        m_valEdit->setPlaceholderText(QStringLiteral("例如：10.20.30.40 或 ${NODE_IP}（落盘格式：IP<TAB>主机名）"));
    } else if (fmt == dep::ConfigFileFormat::Ini) {
        m_secLabel->setVisible(true);
        m_secEdit->setVisible(true);
        m_secLabel->setText(QStringLiteral("节 [Section]:"));
        m_secEdit->setPlaceholderText(QStringLiteral("例如：Node（留空表示全局）"));
        m_keyLabel->setVisible(true);
        m_keyEdit->setVisible(true);
        m_keyLabel->setText(QStringLiteral("键名 (Key):"));
        m_keyEdit->setPlaceholderText(QStringLiteral("例如：host / port"));
        m_valLabel->setText(QStringLiteral("目标值:"));
        m_valEdit->setEnabled(!isDelete);
        m_valEdit->setPlaceholderText(QStringLiteral("输入目标值，支持 ${VAR} 方案变量"));
    } else if (fmt == dep::ConfigFileFormat::KeyValue) {
        m_secLabel->setVisible(false);
        m_secEdit->setVisible(false);
        m_keyLabel->setVisible(true);
        m_keyEdit->setVisible(true);
        m_keyLabel->setText(QStringLiteral("键名 (Key):"));
        m_keyEdit->setPlaceholderText(QStringLiteral("例如：node_host / server.port"));
        m_valLabel->setText(QStringLiteral("目标值:"));
        m_valEdit->setEnabled(!isDelete);
        m_valEdit->setPlaceholderText(QStringLiteral("输入目标值，支持 ${VAR} 方案变量"));
    } else {
        m_secLabel->setVisible(true);
        m_secEdit->setVisible(true);
        m_secLabel->setText(fmt == dep::ConfigFileFormat::RegexReplace
                                ? QStringLiteral("正则表达式:")
                                : QStringLiteral("查找文本:"));
        m_secEdit->setPlaceholderText(QStringLiteral("输入要匹配的原始文本或正则表达式"));
        m_keyLabel->setVisible(false);
        m_keyEdit->setVisible(false);
        m_valLabel->setText(QStringLiteral("替换为:"));
        m_valEdit->setEnabled(!isDelete);
        m_valEdit->setPlaceholderText(QStringLiteral("输入替换后的内容，支持 ${VAR} 方案变量"));
    }
}

void ConfigRulesDialog::updateRulePreview()
{
    const dep::ConfigModifyRule r = ruleFromForm();
    const QString expVal = dep::expandPlanVariables(r.value, m_lastExtractDir, m_planVars);
    const QString expKey = dep::expandPlanVariables(r.key, m_lastExtractDir, m_planVars);
    const QString expCmt = normalizeCommentForDisplay(dep::expandPlanVariables(r.comment, m_lastExtractDir, m_planVars));
    const QString cmtPrefix = expCmt.isEmpty() ? QString() : (expCmt + QStringLiteral("  ↵  "));

    QString preview;
    if (r.action == dep::ConfigModifyAction::InsertComment) {
        preview = (r.format == dep::ConfigFileFormat::Xml)
            ? QStringLiteral("落盘预览：<!-- %1 -->").arg(expVal.trimmed())
            : QStringLiteral("落盘预览：%1").arg(normalizeCommentForDisplay(expVal));
    } else if (r.action == dep::ConfigModifyAction::DeleteKey) {
        preview = QStringLiteral("落盘预览：删除 %1").arg(expKey.isEmpty() ? r.section : (r.section + QLatin1Char('/') + expKey));
    } else if (r.format == dep::ConfigFileFormat::BatchTemplate) {
        const QString rendered = dep::renderBatchTemplatePreview(r.section, r.key, r.value, m_lastExtractDir, m_planVars);
        const QStringList rLines = rendered.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        const QString sample = rLines.isEmpty() ? QStringLiteral("(空)") : rLines.mid(0, 3).join(QStringLiteral(" | "));
        preview = QStringLiteral("批量模板预览（共 %1 行）：%2 ...").arg(rLines.size()).arg(sample);
    } else if (r.format == dep::ConfigFileFormat::Xml) {
        const QString xmlCmt = r.comment.trimmed().isEmpty()
            ? QString()
            : QStringLiteral("<!-- %1 -->  ↵  ").arg(dep::expandPlanVariables(r.comment.trimmed(), m_lastExtractDir, m_planVars));
        QString attr = expKey.trimmed();
        if (attr.startsWith(QLatin1Char('@')))
            attr.remove(0, 1);
        if (!attr.isEmpty())
            preview = QStringLiteral("落盘预览：%1%2/@%3 = \"%4\"").arg(xmlCmt, r.section.trimmed(), attr, expVal);
        else
            preview = QStringLiteral("落盘预览：%1<%2>%3</>").arg(xmlCmt, r.section.trimmed(), expVal);
    } else if (r.format == dep::ConfigFileFormat::HostsMapping) {
        const QString sep = (r.section == QStringLiteral(" ")) ? QStringLiteral(" ") : QStringLiteral("<TAB>");
        preview = QStringLiteral("落盘预览：%1%2%3%4").arg(cmtPrefix, expVal, sep, expKey);
    } else if (r.format == dep::ConfigFileFormat::Ini) {
        const QString sec = r.section.trimmed().isEmpty() ? QString() : QStringLiteral("[%1] ").arg(r.section.trimmed());
        preview = QStringLiteral("落盘预览：%1%2%3=%4").arg(cmtPrefix, sec, expKey, expVal);
    } else if (r.format == dep::ConfigFileFormat::KeyValue) {
        preview = QStringLiteral("落盘预览：%1%2=%3").arg(cmtPrefix, expKey, expVal);
    } else {
        preview = QStringLiteral("落盘预览：替换 “%1” → “%2”").arg(r.section, expVal);
    }
    m_rulePreviewLbl->setText(preview);
    m_rulePreviewLbl->setToolTip(preview);
}

QVector<dep::ConfigModifyRule> ConfigRulesDialog::rules() const
{
    return m_rules;
}

void ConfigRulesDialog::importKeysFromTargetFile()
{
    const QString resolved = dep::resolveStepPath(m_targetFilePath, m_lastExtractDir, m_planVars);
    QString err;
    const QVector<dep::ConfigKeyEntry> keys = dep::inspectConfigFileKeys(
        resolved, &err, m_runAsUser, m_runAsPassword, m_fileEncoding);
    if (keys.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("读取配置文件键"),
                                 err.isEmpty()
                                     ? QStringLiteral("未在该文件中识别到 INI / Key=Value / Hosts 映射项：%1").arg(resolved)
                                     : err);
        return;
    }

    QDialog pickDlg(this);
    pickDlg.setWindowTitle(QStringLiteral("选择要修改的配置项（共 %1 项）").arg(keys.size()));
    pickDlg.resize(740, 480);
    auto *lay = new QVBoxLayout(&pickDlg);
    lay->addWidget(ui::makeLabel(QStringLiteral("勾选需要修改的配置项、Hosts 映射或 XML 节点/属性，导入后可在下方表单中修改目标值："), "hint"));

    auto *filterEdit = new QLineEdit;
    filterEdit->setPlaceholderText(QStringLiteral("输入关键字快速检索节点路径、键名、属性或当前值..."));
    filterEdit->setClearButtonEnabled(true);
    lay->addWidget(filterEdit);

    auto *list = new QListWidget;
    for (const dep::ConfigKeyEntry &k : keys) {
        QString label;
        if (k.section.startsWith(QStringLiteral("xml:"))) {
            const QString xmlPath = k.section.mid(4);
            label = k.key.isEmpty()
                ? QStringLiteral("[XML] %1  =  %2").arg(xmlPath, k.currentValue)
                : QStringLiteral("[XML] %1/%2  =  %3").arg(xmlPath, k.key, k.currentValue);
        } else if (k.section == QLatin1String("hosts")) {
            label = QStringLiteral("[hosts] %1<TAB>%2").arg(k.currentValue, k.key);
        } else {
            label = k.section.isEmpty()
                ? QStringLiteral("%1 = %2").arg(k.key, k.currentValue)
                : QStringLiteral("[%1] %2 = %3").arg(k.section, k.key, k.currentValue);
        }
        auto *it = new QListWidgetItem(label, list);
        it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
        it->setCheckState(Qt::Unchecked);
    }
    lay->addWidget(list, 1);

    connect(filterEdit, &QLineEdit::textChanged, &pickDlg, [list](const QString &kw) {
        const QString q = kw.trimmed();
        for (int i = 0; i < list->count(); ++i) {
            QListWidgetItem *it = list->item(i);
            it->setHidden(!q.isEmpty() && !it->text().contains(q, Qt::CaseInsensitive));
        }
    });

    auto *btns = new QHBoxLayout;
    btns->addStretch(1);
    QPushButton *cancelBtn = new QPushButton(QStringLiteral("取消"));
    QPushButton *okBtn = ui::makeActionButton(QStringLiteral("导入勾选项"), QStringLiteral("add"));
    btns->addWidget(cancelBtn);
    btns->addWidget(okBtn);
    lay->addLayout(btns);
    connect(cancelBtn, &QPushButton::clicked, &pickDlg, &QDialog::reject);
    connect(okBtn, &QPushButton::clicked, &pickDlg, &QDialog::accept);

    if (pickDlg.exec() != QDialog::Accepted)
        return;
    for (int i = 0; i < list->count(); ++i) {
        if (list->item(i)->checkState() == Qt::Checked) {
            const dep::ConfigKeyEntry &k = keys.at(i);
            dep::ConfigModifyRule r;
            r.enabled = true;
            if (k.section.startsWith(QStringLiteral("xml:"))) {
                r.format = dep::ConfigFileFormat::Xml;
                r.section = k.section.mid(4);
            } else if (k.section == QLatin1String("hosts")) {
                r.format = dep::ConfigFileFormat::HostsMapping;
                r.section = QString(); // 默认 TAB
            } else {
                r.format = k.section.isEmpty() ? dep::ConfigFileFormat::KeyValue : dep::ConfigFileFormat::Ini;
                r.section = k.section;
            }
            r.action = dep::ConfigModifyAction::SetOrAdd;
            r.key = k.key;
            r.value = k.currentValue;
            m_rules.append(r);
        }
    }
    rebuildTable();
    if (!m_rules.isEmpty())
        loadRuleIntoForm(m_rules.size() - 1);
}

void ConfigRulesDialog::importCsv()
{
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("导入配置修改规则 CSV"), QString(),
        QStringLiteral("CSV 文件 (*.csv);;所有文件 (*)"));
    if (path.isEmpty())
        return;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, QStringLiteral("导入失败"), QStringLiteral("无法读取 CSV：%1").arg(path));
        return;
    }
    const QString csvEnc = m_csvEncodingCombo ? m_csvEncodingCombo->currentData().toString() : QString();
    QString detectedEnc;
    const QString decoded = dep::decodeBytesWithEncoding(f.readAll(), csvEnc, &detectedEnc);
    const QStringList lines = decoded.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    int imported = 0;
    for (int i = 0; i < lines.size(); ++i) {
        QString ln = lines.at(i).trimmed();
        if (ln.isEmpty() || ln.startsWith(QLatin1Char('#')))
            continue;
        const QStringList cols = ln.split(QLatin1Char(','));
        if (i == 0 && (cols.first().contains(QStringLiteral("格式")) || cols.first().compare(QStringLiteral("format"), Qt::CaseInsensitive) == 0))
            continue;
        if (cols.size() < 4)
            continue;
        dep::ConfigModifyRule r;
        r.enabled = true;
        const QString fmt = cols.at(0).trimmed().toLower();
        if (fmt.contains(QStringLiteral("xml")))
            r.format = dep::ConfigFileFormat::Xml;
        else if (fmt.contains(QStringLiteral("host")))
            r.format = dep::ConfigFileFormat::HostsMapping;
        else if (fmt.contains(QStringLiteral("kv")) || fmt.contains(QStringLiteral("key")))
            r.format = dep::ConfigFileFormat::KeyValue;
        else if (fmt.contains(QStringLiteral("regex")) || fmt.contains(QStringLiteral("正则")))
            r.format = dep::ConfigFileFormat::RegexReplace;
        else if (fmt.contains(QStringLiteral("text")) || fmt.contains(QStringLiteral("文本")))
            r.format = dep::ConfigFileFormat::TextReplace;
        else
            r.format = dep::ConfigFileFormat::Ini;
        r.section = cols.at(1).trimmed();
        r.key = cols.at(2).trimmed();
        r.value = cols.at(3).trimmed();
        if (cols.size() >= 5)
            r.comment = cols.at(4).trimmed();
        if (cols.size() >= 6)
            r.note = cols.at(5).trimmed();
        m_rules.append(r);
        ++imported;
    }
    rebuildTable();
    if (!m_rules.isEmpty())
        loadRuleIntoForm(m_rules.size() - 1);
    ui::showToast(this, ui::ToastTone::Success,
                  QStringLiteral("成功导入 %1 条配置修改规则（解码方式：%2）")
                      .arg(imported)
                      .arg(detectedEnc.isEmpty() ? QStringLiteral("UTF-8") : detectedEnc));
}

void ConfigRulesDialog::exportCsv()
{
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("导出配置修改规则 CSV"), QStringLiteral("config_rules.csv"),
        QStringLiteral("CSV 文件 (*.csv)"));
    if (path.isEmpty())
        return;
    QSaveFile sf(path);
    if (!sf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        QMessageBox::warning(this, QStringLiteral("导出失败"), QStringLiteral("无法写入：%1").arg(path));
        return;
    }
    QString csvText;
    QTextStream ts(&csvText);
    ts << QStringLiteral("格式,节/分隔符/模式,键名/主机名,目标值/IP/注释,上方注释行,备注\n");
    for (const dep::ConfigModifyRule &r : m_rules) {
        ts << dep::configFormatName(r.format) << ','
           << r.section << ','
           << r.key << ','
           << r.value << ','
           << r.comment << ','
           << r.note << '\n';
    }
    const QString chosenEnc = m_csvEncodingCombo ? m_csvEncodingCombo->currentData().toString() : QString();
    const QString writeEnc = chosenEnc.isEmpty() ? QStringLiteral("UTF-8-BOM") : chosenEnc;
    sf.write(dep::encodeTextWithEncoding(csvText, writeEnc));
    sf.commit();
}

void ConfigRulesDialog::previewDiff()
{
    showDiffPreview(m_targetFilePath, m_rules, m_lastExtractDir, m_planVars, this,
                    m_runAsUser, m_runAsPassword, m_fileEncoding);
}

void ConfigRulesDialog::showDiffPreview(const QString &targetFilePath,
                                        const QVector<dep::ConfigModifyRule> &rules,
                                        const QString &lastExtractDir,
                                        const QVector<dep::PlanVariable> &planVars,
                                        QWidget *parent,
                                        const QString &runAsUser,
                                        const QString &runAsPassword,
                                        const QString &fileEncoding)
{
    const dep::ConfigPreviewResult prev = dep::previewConfigModification(
        targetFilePath, rules, lastExtractDir, planVars, runAsUser, runAsPassword, fileEncoding);
    if (!prev.ok) {
        QMessageBox::warning(parent, QStringLiteral("预览失败"), prev.error);
        return;
    }

    const QStringList oldLines = prev.beforeText.split(QLatin1Char('\n'));
    const QStringList newLines = prev.afterText.split(QLatin1Char('\n'));
    QSet<int> oldDiffLines;
    QSet<int> newDiffLines;
    const int maxN = qMax(oldLines.size(), newLines.size());
    for (int i = 0; i < maxN; ++i) {
        const QString a = i < oldLines.size() ? oldLines.at(i) : QString();
        const QString b = i < newLines.size() ? newLines.at(i) : QString();
        if (a != b) {
            if (i < oldLines.size())
                oldDiffLines.insert(i);
            if (i < newLines.size())
                newDiffLines.insert(i);
        }
    }

    QDialog dlg(parent);
    const QString encTag = prev.detectedEncoding.isEmpty()
        ? QString()
        : QStringLiteral("，编码：%1").arg(fileEncoding.trimmed().isEmpty() ? prev.detectedEncoding : fileEncoding.trimmed());
    dlg.setWindowTitle(QStringLiteral("配置修改 Diff 预览（未写入磁盘，生效 %1 条规则%2）")
                           .arg(prev.appliedRuleCount)
                           .arg(encTag));
    dlg.resize(960, 560);
    auto *lay = new QVBoxLayout(&dlg);
    lay->setContentsMargins(10, 10, 10, 10);
    lay->setSpacing(6);

    const QString summary = prev.changeDetails.isEmpty()
        ? QStringLiteral("本次规则未产生文本差异")
        : prev.changeDetails.join(QStringLiteral("；"));
    lay->addWidget(ui::makeLabel(QStringLiteral("变更摘要：%1").arg(summary), "hint"));

    const Theme &theme = Theme::workbench();
    auto *split = new QSplitter(Qt::Horizontal);
    auto *leftBox = new QWidget;
    auto *lLay = new QVBoxLayout(leftBox);
    lLay->setContentsMargins(0, 0, 0, 0);
    lLay->addWidget(ui::makeLabel(QStringLiteral("修改前（原文件）"), "paneTitle"));
    lLay->addWidget(makePreviewEditor(prev.beforeText, oldDiffLines, theme.dangerSoft), 1);

    auto *rightBox = new QWidget;
    auto *rLay = new QVBoxLayout(rightBox);
    rLay->setContentsMargins(0, 0, 0, 0);
    rLay->addWidget(ui::makeLabel(QStringLiteral("修改后（预计落盘）"), "paneTitle"));
    rLay->addWidget(makePreviewEditor(prev.afterText, newDiffLines, theme.successSoft), 1);

    split->addWidget(leftBox);
    split->addWidget(rightBox);
    split->setStretchFactor(0, 1);
    split->setStretchFactor(1, 1);
    lay->addWidget(split, 1);

    auto *btnRow = new QHBoxLayout;
    btnRow->addStretch(1);
    QPushButton *closeBtn = new QPushButton(QStringLiteral("关闭"));
    connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    btnRow->addWidget(closeBtn);
    lay->addLayout(btnRow);

    dlg.exec();
}

// ============================================================================
// PlanVariablesDialog
// ============================================================================

PlanVariablesDialog::PlanVariablesDialog(const QVector<dep::PlanVariable> &vars,
                                         const QMap<QString, QStringList> &usageMap,
                                         QWidget *parent)
    : QDialog(parent)
    , m_usageMap(usageMap)
{
    setWindowTitle(QStringLiteral("方案级环境变量管理（多配置文件共享参数）"));
    resize(780, 420);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(10, 10, 10, 10);
    root->setSpacing(6);

    root->addWidget(ui::makeLabel(
        QStringLiteral("在多个配置文件的修改规则中用 ${变量名} 引用同一参数，既可一次修改全局联动，又会在“结果校验”页自动做跨文件一致性校验。"),
        "hint"));

    auto *toolRow = new QHBoxLayout;
    QPushButton *addBtn = ui::makeActionButton(QStringLiteral("新增变量"), QStringLiteral("add"));
    QPushButton *delBtn = ui::makeActionButton(QStringLiteral("删除选中"), QStringLiteral("delete"));
    toolRow->addWidget(addBtn);
    toolRow->addWidget(delBtn);
    toolRow->addStretch(1);
    root->addLayout(toolRow);

    m_table = new FrozenColumnTableWidget(1);
    ui::configureDataTable(m_table,
                           {QStringLiteral("变量名 (如 NODE_HOST)"),
                            QStringLiteral("变量值"),
                            QStringLiteral("说明"),
                            QStringLiteral("跨文件引用追踪")});
    m_table->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::SelectedClicked
                             | QAbstractItemView::EditKeyPressed);
    m_table->setColumnWidth(0, 160);
    m_table->setColumnWidth(1, 180);
    m_table->setColumnWidth(2, 160);
    m_table->setColumnWidth(3, 230);
    m_table->syncFrozenColumns();
    root->addWidget(m_table, 1);

    for (const dep::PlanVariable &v : vars)
        appendVarRow(v);

    auto *btnRow = new QHBoxLayout;
    btnRow->addStretch(1);
    QPushButton *cancelBtn = new QPushButton(QStringLiteral("取消"));
    QPushButton *okBtn = ui::makeActionButton(QStringLiteral("保存变量"), QStringLiteral("save"));
    btnRow->addWidget(cancelBtn);
    btnRow->addWidget(okBtn);
    root->addLayout(btnRow);

    connect(addBtn, &QPushButton::clicked, this, [this]() {
        appendVarRow(dep::PlanVariable{QStringLiteral("VAR_%1").arg(m_table->rowCount() + 1), QString(), QString()});
        m_table->editCell(m_table->rowCount() - 1, 0);
    });
    connect(delBtn, &QPushButton::clicked, this, [this]() {
        const int r = m_table->currentRow();
        if (r >= 0)
            m_table->removeRow(r);
    });
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    connect(okBtn, &QPushButton::clicked, this, &QDialog::accept);
}

void PlanVariablesDialog::appendVarRow(const dep::PlanVariable &var)
{
    const int row = m_table->rowCount();
    m_table->insertRow(row);
    m_table->setRowHeight(row, 26);
    m_table->setItem(row, 0, new QTableWidgetItem(var.key));
    m_table->setItem(row, 1, new QTableWidgetItem(var.value));
    m_table->setItem(row, 2, new QTableWidgetItem(var.note));
    const QStringList refs = m_usageMap.value(var.key.trimmed());
    const QString refText = refs.isEmpty()
        ? QStringLiteral("尚未被引用")
        : QStringLiteral("%1 处：%2").arg(refs.size()).arg(refs.join(QStringLiteral(", ")));
    auto *refItem = new QTableWidgetItem(refText);
    refItem->setFlags(refItem->flags() & ~Qt::ItemIsEditable);
    refItem->setToolTip(refText);
    m_table->setItem(row, 3, refItem);
}

QVector<dep::PlanVariable> PlanVariablesDialog::variables() const
{
    QVector<dep::PlanVariable> out;
    for (int r = 0; r < m_table->rowCount(); ++r) {
        dep::PlanVariable v;
        if (QTableWidgetItem *it = m_table->item(r, 0))
            v.key = it->text().trimmed();
        if (QTableWidgetItem *it = m_table->item(r, 1))
            v.value = it->text();
        if (QTableWidgetItem *it = m_table->item(r, 2))
            v.note = it->text();
        if (!v.key.isEmpty())
            out.append(v);
    }
    return out;
}

// ============================================================================
// AllConfigsDialog — 全方案「配置修改」总表单（集中编辑 + 一键总 CSV 导入导出）
// ============================================================================

namespace {

QComboBox *makeFormatCellCombo(dep::ConfigFileFormat fmt)
{
    auto *cb = new QComboBox;
    cb->addItem(QStringLiteral("INI/CONF"), static_cast<int>(dep::ConfigFileFormat::Ini));
    cb->addItem(QStringLiteral("Key=Value"), static_cast<int>(dep::ConfigFileFormat::KeyValue));
    cb->addItem(QStringLiteral("Hosts映射"), static_cast<int>(dep::ConfigFileFormat::HostsMapping));
    cb->addItem(QStringLiteral("XML节点/属性"), static_cast<int>(dep::ConfigFileFormat::Xml));
    cb->addItem(QStringLiteral("批量模板生成"), static_cast<int>(dep::ConfigFileFormat::BatchTemplate));
    cb->addItem(QStringLiteral("文本替换"), static_cast<int>(dep::ConfigFileFormat::TextReplace));
    cb->addItem(QStringLiteral("正则替换"), static_cast<int>(dep::ConfigFileFormat::RegexReplace));
    const int idx = cb->findData(static_cast<int>(fmt));
    cb->setCurrentIndex(idx >= 0 ? idx : 0);
    return cb;
}

QComboBox *makeActionCellCombo(dep::ConfigModifyAction act)
{
    auto *cb = new QComboBox;
    cb->addItem(QStringLiteral("修改或新增"), static_cast<int>(dep::ConfigModifyAction::SetOrAdd));
    cb->addItem(QStringLiteral("仅修改已有"), static_cast<int>(dep::ConfigModifyAction::UpdateOnly));
    cb->addItem(QStringLiteral("删除键/节点"), static_cast<int>(dep::ConfigModifyAction::DeleteKey));
    cb->addItem(QStringLiteral("插入注释行"), static_cast<int>(dep::ConfigModifyAction::InsertComment));
    const int idx = cb->findData(static_cast<int>(act));
    cb->setCurrentIndex(idx >= 0 ? idx : 0);
    return cb;
}

} // namespace

AllConfigsDialog::AllConfigsDialog(const QVector<dep::MasterConfigRow> &rows, QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(QStringLiteral("全方案配置修改总表（集中编辑 / 一键总 CSV 导入导出）"));
    resize(1180, 660);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(10, 8, 10, 8);
    root->setSpacing(6);

    auto *toolRow = new QHBoxLayout;
    toolRow->setSpacing(5);
    QPushButton *addBtn = ui::makeActionButton(QStringLiteral("新增配置行"), QStringLiteral("add"));
    QPushButton *dupBtn = new QPushButton(QStringLiteral("复制当前行"));
    QPushButton *delBtn = ui::makeActionButton(QStringLiteral("删除选中"), QStringLiteral("delete"));
    QPushButton *importBtn = ui::makeActionButton(QStringLiteral("一键导入总 CSV"), QStringLiteral("folder"));
    QPushButton *exportBtn = ui::makeActionButton(QStringLiteral("一键导出总 CSV"), QStringLiteral("export"));
    QPushButton *tplBtn = new QPushButton(QStringLiteral("导出模板 CSV"));
    tplBtn->setToolTip(QStringLiteral("导出包含 INI、CONF、Hosts、XML 与注释行示例的标准 CSV 模板，可用 Excel/WPS 编辑后一键导入"));

    m_csvEncodingCombo = new QComboBox;
    m_csvEncodingCombo->addItem(QStringLiteral("CSV: 自动(UTF-8/GBK)"), QString());
    m_csvEncodingCombo->addItem(QStringLiteral("CSV: UTF-8 BOM (Excel)"), QStringLiteral("UTF-8-BOM"));
    m_csvEncodingCombo->addItem(QStringLiteral("CSV: UTF-8"), QStringLiteral("UTF-8"));
    m_csvEncodingCombo->addItem(QStringLiteral("CSV: GB18030 / GBK"), QStringLiteral("GB18030"));
    m_csvEncodingCombo->setToolTip(QStringLiteral("设置一键导入/导出总 CSV 的字符编码（导出自动默认为 Excel 兼容的 UTF-8 BOM）"));

    toolRow->addWidget(addBtn);
    toolRow->addWidget(dupBtn);
    toolRow->addWidget(delBtn);
    toolRow->addSpacing(8);
    toolRow->addWidget(importBtn);
    toolRow->addWidget(exportBtn);
    toolRow->addWidget(tplBtn);
    toolRow->addWidget(m_csvEncodingCombo);
    toolRow->addStretch(1);
    root->addLayout(toolRow);

    auto *filterRow = new QHBoxLayout;
    filterRow->setSpacing(6);
    filterRow->addWidget(ui::makeLabel(QStringLiteral("筛选目标文件:"), "fieldLabel"));
    m_fileFilterCombo = new QComboBox;
    m_fileFilterCombo->setMinimumWidth(240);
    m_fileFilterCombo->setMaximumWidth(360);
    m_searchEdit = new QLineEdit;
    m_searchEdit->setPlaceholderText(QStringLiteral("输入关键字实时检索（步骤名、文件路径、节/路径、键名、新值、备注）..."));
    m_searchEdit->setClearButtonEnabled(true);
    m_statsLabel = ui::makeLabel(QString(), "hint");
    filterRow->addWidget(m_fileFilterCombo);
    filterRow->addWidget(m_searchEdit, 1);
    filterRow->addWidget(m_statsLabel);
    root->addLayout(filterRow);

    m_table = new FrozenColumnTableWidget(1);
    ui::configureDataTable(m_table, {
        QStringLiteral("启用"), QStringLiteral("流程组"), QStringLiteral("步骤名称"),
        QStringLiteral("目标配置文件"), QStringLiteral("执行用户"), QStringLiteral("文件编码"),
        QStringLiteral("格式"), QStringLiteral("操作"), QStringLiteral("节 / 路径"),
        QStringLiteral("键 / 属性 / 主机名"), QStringLiteral("新值 / IP / 注释"),
        QStringLiteral("附加注释"), QStringLiteral("备注")
    });
    m_table->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed | QAbstractItemView::AnyKeyPressed);
    m_table->setColumnWidth(0, 48);
    m_table->setColumnWidth(1, 130);
    m_table->setColumnWidth(2, 135);
    m_table->setColumnWidth(3, 210);
    m_table->setColumnWidth(4, 72);
    m_table->setColumnWidth(5, 78);
    m_table->setColumnWidth(6, 108);
    m_table->setColumnWidth(7, 100);
    m_table->setColumnWidth(8, 150);
    m_table->setColumnWidth(9, 130);
    m_table->setColumnWidth(10, 145);
    m_table->setColumnWidth(11, 130);
    m_table->setColumnWidth(12, 110);
    m_table->syncFrozenColumns();
    root->addWidget(m_table, 1);

    auto *bottomRow = new QHBoxLayout;
    bottomRow->addWidget(ui::makeLabel(
        QStringLiteral("提示：双击任意单元格即可直接修改；按“流程组 + 目标文件 + 步骤名”自动归组同步至方案，不会影响解压、目录、SQL 等其他步骤。"),
        "hint"), 1);
    QPushButton *cancelBtn = new QPushButton(QStringLiteral("取消"));
    QPushButton *okBtn = ui::makeActionButton(QStringLiteral("保存并同步到方案"), QStringLiteral("save"));
    bottomRow->addWidget(cancelBtn);
    bottomRow->addWidget(okBtn);
    root->addLayout(bottomRow);

    populateTable(rows);

    connect(addBtn, &QPushButton::clicked, this, [this]() {
        dep::MasterConfigRow nr;
        nr.rule.enabled = true;
        nr.rule.format = dep::ConfigFileFormat::Ini;
        nr.rule.action = dep::ConfigModifyAction::SetOrAdd;
        const int cur = m_table->currentRow();
        if (cur >= 0 && cur < m_table->rowCount()) {
            const auto all = this->rows();
            if (cur < all.size()) {
                nr.groupPath = all.at(cur).groupPath;
                nr.stepName = all.at(cur).stepName;
                nr.targetPath = all.at(cur).targetPath;
                nr.runAsUser = all.at(cur).runAsUser;
                nr.configEncoding = all.at(cur).configEncoding;
                nr.rule.format = all.at(cur).rule.format;
            }
        } else {
            nr.groupPath = QStringLiteral("配置文件修改");
        }
        appendRow(nr);
        refreshFileFilterAndStats();
        const int newRow = m_table->rowCount() - 1;
        m_table->setCurrentCell(newRow, nr.targetPath.isEmpty() ? 3 : 9);
        m_table->editCell(newRow, nr.targetPath.isEmpty() ? 3 : 9);
    });

    connect(dupBtn, &QPushButton::clicked, this, [this]() {
        const int cur = m_table->currentRow();
        const auto all = this->rows();
        if (cur < 0 || cur >= all.size())
            return;
        appendRow(all.at(cur));
        refreshFileFilterAndStats();
        m_table->setCurrentCell(m_table->rowCount() - 1, 9);
    });

    connect(delBtn, &QPushButton::clicked, this, [this]() {
        QList<int> toRemove;
        for (const QTableWidgetSelectionRange &rng : m_table->selectedRanges()) {
            for (int r = rng.topRow(); r <= rng.bottomRow(); ++r) {
                if (!toRemove.contains(r))
                    toRemove.append(r);
            }
        }
        if (toRemove.isEmpty() && m_table->currentRow() >= 0)
            toRemove.append(m_table->currentRow());
        std::sort(toRemove.begin(), toRemove.end(), std::greater<int>());
        for (int r : toRemove) {
            if (r >= 0 && r < m_table->rowCount())
                m_table->removeRow(r);
        }
        refreshFileFilterAndStats();
    });

    connect(importBtn, &QPushButton::clicked, this, &AllConfigsDialog::importMasterCsv);
    connect(exportBtn, &QPushButton::clicked, this, &AllConfigsDialog::exportMasterCsv);
    connect(tplBtn, &QPushButton::clicked, this, &AllConfigsDialog::exportTemplateCsv);
    connect(m_fileFilterCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, [this](int) { applyFilters(); });
    connect(m_searchEdit, &QLineEdit::textChanged, this, [this](const QString &) { applyFilters(); });
    connect(m_table, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *it) {
        if (!m_updatingFilter && it && it->column() == 3)
            refreshFileFilterAndStats();
    });
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    connect(okBtn, &QPushButton::clicked, this, &QDialog::accept);
}

void AllConfigsDialog::appendRow(const dep::MasterConfigRow &row)
{
    const int r = m_table->rowCount();
    m_table->insertRow(r);
    m_table->setRowHeight(r, 28);

    auto *chk = new QTableWidgetItem;
    chk->setFlags((chk->flags() | Qt::ItemIsUserCheckable) & ~Qt::ItemIsEditable);
    chk->setCheckState(row.rule.enabled ? Qt::Checked : Qt::Unchecked);
    m_table->setItem(r, 0, chk);

    m_table->setItem(r, 1, new QTableWidgetItem(row.groupPath));
    m_table->setItem(r, 2, new QTableWidgetItem(row.stepName));
    m_table->setItem(r, 3, new QTableWidgetItem(row.targetPath));
    m_table->setItem(r, 4, new QTableWidgetItem(row.runAsUser));
    m_table->setItem(r, 5, new QTableWidgetItem(row.configEncoding));
    m_table->setCellWidget(r, 6, makeFormatCellCombo(row.rule.format));
    m_table->setCellWidget(r, 7, makeActionCellCombo(row.rule.action));
    m_table->setItem(r, 8, new QTableWidgetItem(row.rule.section));
    m_table->setItem(r, 9, new QTableWidgetItem(row.rule.key));
    m_table->setItem(r, 10, new QTableWidgetItem(row.rule.value));
    m_table->setItem(r, 11, new QTableWidgetItem(row.rule.comment));
    m_table->setItem(r, 12, new QTableWidgetItem(row.rule.note));
}

void AllConfigsDialog::populateTable(const QVector<dep::MasterConfigRow> &rows)
{
    m_updatingFilter = true;
    m_table->setRowCount(0);
    for (const dep::MasterConfigRow &row : rows)
        appendRow(row);
    m_updatingFilter = false;
    refreshFileFilterAndStats();
}

void AllConfigsDialog::refreshFileFilterAndStats()
{
    m_updatingFilter = true;
    const QString prevSelected = m_fileFilterCombo->currentData().toString();
    QStringList files;
    QSet<QString> seen;
    for (int r = 0; r < m_table->rowCount(); ++r) {
        const QString p = m_table->item(r, 3) ? m_table->item(r, 3)->text().trimmed() : QString();
        if (!p.isEmpty() && !seen.contains(p)) {
            seen.insert(p);
            files.append(p);
        }
    }
    m_fileFilterCombo->clear();
    m_fileFilterCombo->addItem(QStringLiteral("全部目标文件 (%1)").arg(files.size()), QString());
    for (const QString &f : files)
        m_fileFilterCombo->addItem(f, f);
    const int idx = m_fileFilterCombo->findData(prevSelected);
    m_fileFilterCombo->setCurrentIndex(idx >= 0 ? idx : 0);
    m_updatingFilter = false;
    applyFilters();
}

void AllConfigsDialog::applyFilters()
{
    if (m_updatingFilter)
        return;
    const QString targetFilter = m_fileFilterCombo->currentData().toString();
    const QString kw = m_searchEdit->text().trimmed();
    QSet<QString> distinctFiles;
    int visibleCount = 0;
    for (int r = 0; r < m_table->rowCount(); ++r) {
        auto textAt = [this, r](int c) -> QString {
            return m_table->item(r, c) ? m_table->item(r, c)->text() : QString();
        };
        const QString target = textAt(3).trimmed();
        if (!target.isEmpty())
            distinctFiles.insert(target);

        bool match = true;
        if (!targetFilter.isEmpty() && target != targetFilter)
            match = false;
        if (match && !kw.isEmpty()) {
            match = textAt(1).contains(kw, Qt::CaseInsensitive)
                || textAt(2).contains(kw, Qt::CaseInsensitive)
                || target.contains(kw, Qt::CaseInsensitive)
                || textAt(4).contains(kw, Qt::CaseInsensitive)
                || textAt(8).contains(kw, Qt::CaseInsensitive)
                || textAt(9).contains(kw, Qt::CaseInsensitive)
                || textAt(10).contains(kw, Qt::CaseInsensitive)
                || textAt(11).contains(kw, Qt::CaseInsensitive)
                || textAt(12).contains(kw, Qt::CaseInsensitive);
        }
        m_table->setRowHidden(r, !match);
        if (match)
            ++visibleCount;
    }
    m_statsLabel->setText(QStringLiteral("共 %1 个配置文件，%2 条规则（当前显示 %3 条）")
                              .arg(distinctFiles.size())
                              .arg(m_table->rowCount())
                              .arg(visibleCount));
}

QVector<dep::MasterConfigRow> AllConfigsDialog::rows() const
{
    QVector<dep::MasterConfigRow> out;
    out.reserve(m_table->rowCount());
    for (int r = 0; r < m_table->rowCount(); ++r) {
        auto textAt = [this, r](int c) -> QString {
            return m_table->item(r, c) ? m_table->item(r, c)->text() : QString();
        };
        dep::MasterConfigRow row;
        row.groupPath = textAt(1).trimmed();
        row.stepName = textAt(2).trimmed();
        row.targetPath = textAt(3).trimmed();
        row.runAsUser = textAt(4).trimmed();
        row.configEncoding = textAt(5).trimmed();
        row.rule.enabled = (m_table->item(r, 0) && m_table->item(r, 0)->checkState() == Qt::Checked);
        if (auto *fmtCb = qobject_cast<QComboBox *>(m_table->cellWidget(r, 6)))
            row.rule.format = static_cast<dep::ConfigFileFormat>(fmtCb->currentData().toInt());
        if (auto *actCb = qobject_cast<QComboBox *>(m_table->cellWidget(r, 7)))
            row.rule.action = static_cast<dep::ConfigModifyAction>(actCb->currentData().toInt());
        row.rule.section = textAt(8);
        row.rule.key = textAt(9);
        row.rule.value = textAt(10);
        row.rule.comment = textAt(11);
        row.rule.note = textAt(12);
        out.append(row);
    }
    return out;
}

void AllConfigsDialog::importMasterCsv()
{
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("选择要一键导入的总配置 CSV 文件"), QString(),
        QStringLiteral("CSV 文件 (*.csv);;所有文件 (*)"));
    if (path.isEmpty())
        return;

    const QString enc = m_csvEncodingCombo ? m_csvEncodingCombo->currentData().toString() : QString();
    QVector<dep::MasterConfigRow> imported;
    QString err;
    if (!dep::importAllConfigsFromCsv(path, enc, &imported, &err)) {
        QMessageBox::warning(this, QStringLiteral("导入总配置 CSV 失败"), err);
        return;
    }

    bool replaceAll = false;
    if (m_table->rowCount() > 0) {
        QMessageBox box(this);
        box.setWindowTitle(QStringLiteral("选择导入方式"));
        box.setText(QStringLiteral("已从 CSV 解析 %1 条配置修改规则，请选择导入方式：").arg(imported.size()));
        QPushButton *mergeBtn = box.addButton(QStringLiteral("合并更新（按目标文件更新/追加）"), QMessageBox::AcceptRole);
        QPushButton *replaceBtn = box.addButton(QStringLiteral("替换总表全部配置"), QMessageBox::DestructiveRole);
        QPushButton *cancelBtn = box.addButton(QStringLiteral("取消"), QMessageBox::RejectRole);
        box.setDefaultButton(mergeBtn);
        box.exec();
        if (box.clickedButton() == cancelBtn)
            return;
        replaceAll = (box.clickedButton() == replaceBtn);
    }

    if (replaceAll) {
        populateTable(imported);
    } else {
        // 合并模式：保留其他目标文件的已有规则，同目标文件则用导入的规则替换，并追加新文件规则
        QSet<QString> importedTargets;
        for (const dep::MasterConfigRow &r : imported)
            importedTargets.insert(r.targetPath.trimmed());
        QVector<dep::MasterConfigRow> merged;
        for (const dep::MasterConfigRow &old : this->rows()) {
            if (!importedTargets.contains(old.targetPath.trimmed()))
                merged.append(old);
        }
        for (const dep::MasterConfigRow &r : imported)
            merged.append(r);
        populateTable(merged);
    }

    ui::showToast(this, ui::ToastTone::Success,
                  QStringLiteral("已%1 %2 条配置修改规则到总表，点击「保存并同步到方案」即可生效")
                      .arg(replaceAll ? QStringLiteral("替换导入") : QStringLiteral("合并导入"))
                      .arg(imported.size()));
}

void AllConfigsDialog::exportMasterCsv()
{
    const QVector<dep::MasterConfigRow> currentRows = this->rows();
    if (currentRows.isEmpty()) {
        ui::showToast(this, ui::ToastTone::Info,
                      QStringLiteral("当前总表为空，可先新增配置行或点击「导出模板 CSV」生成示例"));
        return;
    }
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("一键导出全部配置修改为总 CSV"),
        QStringLiteral("all_configs_master.csv"),
        QStringLiteral("CSV 文件 (*.csv)"));
    if (path.isEmpty())
        return;
    QString enc = m_csvEncodingCombo ? m_csvEncodingCombo->currentData().toString() : QString();
    if (enc.isEmpty())
        enc = QStringLiteral("UTF-8-BOM");
    QString err;
    if (!dep::exportAllConfigsToCsv(currentRows, path, enc, &err)) {
        QMessageBox::warning(this, QStringLiteral("导出失败"), err);
        return;
    }
    ui::showToast(this, ui::ToastTone::Success,
                  QStringLiteral("已导出 %1 条配置修改规则（编码：%2）至 %3")
                      .arg(currentRows.size()).arg(enc, path), 3600);
}

void AllConfigsDialog::exportTemplateCsv()
{
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("导出总配置 CSV 示例模板"),
        QStringLiteral("all_configs_template.csv"),
        QStringLiteral("CSV 文件 (*.csv)"));
    if (path.isEmpty())
        return;
    QString enc = m_csvEncodingCombo ? m_csvEncodingCombo->currentData().toString() : QString();
    if (enc.isEmpty())
        enc = QStringLiteral("UTF-8-BOM");
    QString err;
    if (!dep::exportMasterConfigTemplateCsv(path, enc, &err)) {
        QMessageBox::warning(this, QStringLiteral("导出模板失败"), err);
        return;
    }
    ui::showToast(this, ui::ToastTone::Success,
                  QStringLiteral("已导出总配置模板至 %1，用 Excel/WPS 编辑后即可一键导入").arg(path), 3600);
}

// ============================================================================
// BatchTemplateDialog — 批量模板表单（填 A 列清单 -> 按顺序展开 B 列模板）
// ============================================================================

BatchTemplateDialog::BatchTemplateDialog(const dep::ConfigModifyRule &initialRule,
                                         const QString &lastExtractDir,
                                         const QVector<dep::PlanVariable> &planVars,
                                         QWidget *parent)
    : QDialog(parent)
    , m_lastExtractDir(lastExtractDir)
    , m_planVars(planVars)
{
    setWindowTitle(QStringLiteral("批量模板生成表单（A 列数据 + 顺序序号 → 自动生成配置内容）"));
    resize(1020, 620);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(10, 8, 10, 8);
    root->setSpacing(6);

    auto *optRow = new QHBoxLayout;
    optRow->setSpacing(6);
    optRow->addWidget(ui::makeLabel(QStringLiteral("起始序号 {INDEX}:"), "fieldLabel"));
    m_startSpin = new QSpinBox;
    m_startSpin->setRange(0, 99999);
    m_startSpin->setValue(1);
    m_startSpin->setFixedWidth(68);
    optRow->addWidget(m_startSpin);

    optRow->addWidget(ui::makeLabel(QStringLiteral("已有序号处理:"), "fieldLabel"));
    m_conflictCombo = new QComboBox;
    m_conflictCombo->addItem(QStringLiteral("清空原有序号后重排"), QStringLiteral("replace_all"));
    m_conflictCombo->addItem(QStringLiteral("顺着已有最大序号向下排"), QStringLiteral("continue"));
    m_conflictCombo->addItem(QStringLiteral("仅覆盖同序号键"), QStringLiteral("overwrite"));
    m_conflictCombo->setToolTip(QStringLiteral("当 [NODE__NO_NAME] 等索引节已有 1=...、2=... 序号时的处理策略"));
    optRow->addWidget(m_conflictCombo);

    optRow->addWidget(ui::makeLabel(QStringLiteral("写入模式:"), "fieldLabel"));
    m_modeCombo = new QComboBox;
    m_modeCombo->addItem(QStringLiteral("INI 按节合并写入"), QStringLiteral("ini_merge"));
    m_modeCombo->addItem(QStringLiteral("纯文本块逐项追加"), QStringLiteral("raw_block"));
    m_modeCombo->addItem(QStringLiteral("原位替换已有同名键行（空白/TAB/等号）"), QStringLiteral("replace_keys"));
    m_modeCombo->setToolTip(QStringLiteral(
        "• INI 按节合并写入：按 [节] 合并键值；\n"
        "• 纯文本块逐项追加：按顺序直接追加；\n"
        "• 原位替换已有同名键行：自动删除文件中所有同名键行（如多行 name tom/jam/tim），并在原位写入新列表。"));
    optRow->addWidget(m_modeCombo);

    QPushButton *sampleBtn = ui::makeActionButton(QStringLiteral("载入节点示例"), QStringLiteral("refresh"));
    optRow->addStretch(1);
    optRow->addWidget(sampleBtn);
    root->addLayout(optRow);

    auto *posRow = new QHBoxLayout;
    posRow->setSpacing(6);
    posRow->addWidget(ui::makeLabel(QStringLiteral("[{ITEM}] 放置位置:"), "fieldLabel"));
    m_posCombo = new QComboBox;
    m_posCombo->addItem(QStringLiteral("放在配置文件最上面"), QStringLiteral("top"));
    m_posCombo->addItem(QStringLiteral("放在指定 [节] 前面（并清空该节之前全部旧配置）"), QStringLiteral("replace_before"));
    m_posCombo->addItem(QStringLiteral("放在指定 [节] 前面（保留原节前内容）"), QStringLiteral("before"));
    m_posCombo->addItem(QStringLiteral("追加到文件末尾"), QStringLiteral("bottom"));
    posRow->addWidget(m_posCombo);

    QLabel *anchorLbl = ui::makeLabel(QStringLiteral("指定锚点节名:"), "fieldLabel");
    m_anchorEdit = new QLineEdit;
    m_anchorEdit->setPlaceholderText(QStringLiteral("可输入任意节名或 ${VAR} 变量，例如 server 或 ${ANCHOR_SEC}"));
    m_anchorEdit->setText(QStringLiteral("server"));
    m_anchorEdit->setMaximumWidth(280);
    QPushButton *anchorVarBtn = new QPushButton(QStringLiteral("插入变量"));
    anchorVarBtn->setToolTip(QStringLiteral("向锚点节名插入方案级环境变量（如 ${ANCHOR_SEC}）"));
    posRow->addWidget(anchorLbl);
    posRow->addWidget(m_anchorEdit, 1);
    posRow->addWidget(anchorVarBtn);
    posRow->addStretch(1);
    root->addLayout(posRow);

    auto updateAnchorVisibility = [this, anchorLbl, anchorVarBtn]() {
        const QString p = m_posCombo->currentData().toString();
        const bool needAnchor = (p == QStringLiteral("before") || p == QStringLiteral("replace_before"));
        anchorLbl->setVisible(needAnchor);
        m_anchorEdit->setVisible(needAnchor);
        anchorVarBtn->setVisible(needAnchor);
    };
    updateAnchorVisibility();

    connect(anchorVarBtn, &QPushButton::clicked, this, [this, anchorVarBtn]() {
        QMenu menu(this);
        if (m_planVars.isEmpty()) {
            QAction *empty = menu.addAction(QStringLiteral("（当前方案暂无环境变量，可在配置页顶部「环境变量」新增）"));
            empty->setEnabled(false);
        } else {
            for (const dep::PlanVariable &v : m_planVars) {
                QAction *act = menu.addAction(QStringLiteral("${%1}  (%2)").arg(v.key, v.value));
                connect(act, &QAction::triggered, this, [this, k = v.key]() {
                    m_anchorEdit->insert(QStringLiteral("${%1}").arg(k));
                    m_anchorEdit->setFocus();
                });
            }
        }
        menu.exec(anchorVarBtn->mapToGlobal(QPoint(0, anchorVarBtn->height())));
    });

    QSplitter *mainSplit = ui::makeSplitter(Qt::Horizontal, this);

    // ---- 左侧：A 列清单数据表单 ----
    auto *leftPane = new QWidget;
    auto *leftLay = new QVBoxLayout(leftPane);
    leftLay->setContentsMargins(0, 0, 4, 0);
    leftLay->setSpacing(5);
    leftLay->addWidget(ui::makeLabel(QStringLiteral("① 填写 A 列数据（按顺序生成序号 {INDEX}）"), "paneTitle"));

    auto *itemTool = new QHBoxLayout;
    itemTool->setSpacing(4);
    QPushButton *addRowBtn = ui::makeActionButton(QStringLiteral("新增一行"), QStringLiteral("add"));
    QPushButton *delRowBtn = ui::makeActionButton(QStringLiteral("删除选中"), QStringLiteral("delete"));
    QPushButton *pasteBtn = new QPushButton(QStringLiteral("批量粘贴多行"));
    pasteBtn->setToolTip(QStringLiteral("可直接从 Excel/WPS 复制整列名称粘贴进来，每行自动成为一条 A 列数据"));
    itemTool->addWidget(addRowBtn);
    itemTool->addWidget(delRowBtn);
    itemTool->addWidget(pasteBtn);
    itemTool->addStretch(1);
    leftLay->addLayout(itemTool);

    m_itemsTable = new FrozenColumnTableWidget(1);
    ui::configureDataTable(m_itemsTable, {
        QStringLiteral("序号"), QStringLiteral("A 列数据 {ITEM}"), QStringLiteral("附加列 {COL2} (可选)")
    });
    m_itemsTable->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed | QAbstractItemView::AnyKeyPressed);
    m_itemsTable->setColumnWidth(0, 52);
    m_itemsTable->setColumnWidth(1, 165);
    m_itemsTable->setColumnWidth(2, 130);
    m_itemsTable->syncFrozenColumns();
    leftLay->addWidget(m_itemsTable, 1);

    // ---- 右侧：上=B 列配置模板，下=实时生成预览 ----
    auto *rightPane = new QWidget;
    auto *rightLay = new QVBoxLayout(rightPane);
    rightLay->setContentsMargins(4, 0, 0, 0);
    rightLay->setSpacing(5);

    auto *tplHead = new QHBoxLayout;
    tplHead->setSpacing(4);
    tplHead->addWidget(ui::makeLabel(QStringLiteral("② 配置模板（黑色固定不变，占位符按序替换）"), "paneTitle"), 1);
    QPushButton *insItemBtn = new QPushButton(QStringLiteral("+ {ITEM}"));
    QPushButton *insIdxBtn = new QPushButton(QStringLiteral("+ {INDEX}"));
    QPushButton *insCol2Btn = new QPushButton(QStringLiteral("+ {COL2}"));
    tplHead->addWidget(insItemBtn);
    tplHead->addWidget(insIdxBtn);
    tplHead->addWidget(insCol2Btn);
    rightLay->addLayout(tplHead);

    QSplitter *rightSplit = ui::makeSplitter(Qt::Vertical, rightPane);
    m_templateEdit = new QPlainTextEdit;
    QFont mono = m_templateEdit->font();
    mono.setFamily(QStringLiteral("DejaVu Sans Mono"));
    mono.setStyleHint(QFont::Monospace);
    mono.setPixelSize(12);
    m_templateEdit->setFont(mono);
    m_templateEdit->setPlaceholderText(QStringLiteral(
        "[{ITEM}]\nTYPE=1\nNODE_NO={INDEX}\nANGE=10\nSCRIPT=UUU\n[NODE__NO_NAME]\n{INDEX}={ITEM}"));

    auto *prevWrap = new QWidget;
    auto *prevLay = new QVBoxLayout(prevWrap);
    prevLay->setContentsMargins(0, 4, 0, 0);
    prevLay->setSpacing(4);
    prevLay->addWidget(ui::makeLabel(QStringLiteral("③ 实时生成结果预览（将直接写入目标配置文件）"), "fieldLabel"));
    m_previewEdit = new QPlainTextEdit;
    m_previewEdit->setReadOnly(true);
    m_previewEdit->setFont(mono);
    prevLay->addWidget(m_previewEdit, 1);

    rightSplit->addWidget(m_templateEdit);
    rightSplit->addWidget(prevWrap);
    rightSplit->setStretchFactor(0, 1);
    rightSplit->setStretchFactor(1, 1);
    rightLay->addWidget(rightSplit, 1);

    mainSplit->addWidget(leftPane);
    mainSplit->addWidget(rightPane);
    mainSplit->setStretchFactor(0, 0);
    mainSplit->setStretchFactor(1, 1);
    leftPane->setMinimumWidth(330);
    root->addWidget(mainSplit, 1);

    auto *bottomRow = new QHBoxLayout;
    bottomRow->setSpacing(6);
    bottomRow->addWidget(ui::makeLabel(QStringLiteral("规则备注:"), "fieldLabel"));
    m_noteEdit = new QLineEdit;
    m_noteEdit->setPlaceholderText(QStringLiteral("可选：如 批量生成集群节点与 NODE__NO_NAME 映射"));
    QPushButton *cancelBtn = new QPushButton(QStringLiteral("取消"));
    QPushButton *okBtn = ui::makeActionButton(QStringLiteral("确定生成规则"), QStringLiteral("save"));
    bottomRow->addWidget(m_noteEdit, 1);
    bottomRow->addWidget(cancelBtn);
    bottomRow->addWidget(okBtn);
    root->addLayout(bottomRow);

    loadFromRule(initialRule);
    updateAnchorVisibility();

    connect(addRowBtn, &QPushButton::clicked, this, [this]() {
        appendItemRow(QStringLiteral("name_%1").arg(m_itemsTable->rowCount() + 1));
        refreshIndicesAndPreview();
        const int r = m_itemsTable->rowCount() - 1;
        m_itemsTable->setCurrentCell(r, 1);
        m_itemsTable->editCell(r, 1);
    });
    connect(delRowBtn, &QPushButton::clicked, this, [this]() {
        const int r = m_itemsTable->currentRow();
        if (r >= 0 && r < m_itemsTable->rowCount()) {
            m_itemsTable->removeRow(r);
            refreshIndicesAndPreview();
        }
    });
    connect(pasteBtn, &QPushButton::clicked, this, &BatchTemplateDialog::pasteMultiLineItems);
    connect(sampleBtn, &QPushButton::clicked, this, &BatchTemplateDialog::loadDefaultNodeExample);
    connect(insItemBtn, &QPushButton::clicked, this, [this]() { m_templateEdit->insertPlainText(QStringLiteral("{ITEM}")); });
    connect(insIdxBtn, &QPushButton::clicked, this, [this]() { m_templateEdit->insertPlainText(QStringLiteral("{INDEX}")); });
    connect(insCol2Btn, &QPushButton::clicked, this, [this]() { m_templateEdit->insertPlainText(QStringLiteral("{COL2}")); });

    connect(m_startSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) { refreshIndicesAndPreview(); });
    connect(m_modeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) { refreshIndicesAndPreview(); });
    connect(m_conflictCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) { refreshIndicesAndPreview(); });
    connect(m_posCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, updateAnchorVisibility](int) {
        updateAnchorVisibility();
        refreshIndicesAndPreview();
    });
    connect(m_anchorEdit, &QLineEdit::textChanged, this, [this](const QString &) { refreshIndicesAndPreview(); });
    connect(m_templateEdit, &QPlainTextEdit::textChanged, this, &BatchTemplateDialog::refreshIndicesAndPreview);
    connect(m_itemsTable, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *) {
        if (!m_updating)
            refreshIndicesAndPreview();
    });
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    connect(okBtn, &QPushButton::clicked, this, [this]() {
        const dep::ConfigModifyRule r = buildRule();
        if (r.key.trimmed().isEmpty() || r.value.trimmed().isEmpty()) {
            QMessageBox::warning(this, QStringLiteral("请完善表单"),
                                 QStringLiteral("请至少填写 1 条 A 列数据与 B 列配置模板。"));
            return;
        }
        accept();
    });
}

void BatchTemplateDialog::appendItemRow(const QString &col1, const QString &col2)
{
    m_updating = true;
    const int r = m_itemsTable->rowCount();
    m_itemsTable->insertRow(r);
    m_itemsTable->setRowHeight(r, 26);
    auto *idxIt = new QTableWidgetItem(QString::number(m_startSpin->value() + r));
    idxIt->setFlags(idxIt->flags() & ~Qt::ItemIsEditable);
    idxIt->setTextAlignment(Qt::AlignCenter);
    m_itemsTable->setItem(r, 0, idxIt);
    m_itemsTable->setItem(r, 1, new QTableWidgetItem(col1));
    m_itemsTable->setItem(r, 2, new QTableWidgetItem(col2));
    m_updating = false;
}

void BatchTemplateDialog::loadDefaultNodeExample()
{
    m_updating = true;
    m_startSpin->setValue(1);
    m_modeCombo->setCurrentIndex(0);
    m_itemsTable->setRowCount(0);
    m_updating = false;

    appendItemRow(QStringLiteral("name_a"));
    appendItemRow(QStringLiteral("name_b"));
    appendItemRow(QStringLiteral("name_c"));

    m_templateEdit->setPlainText(QStringLiteral(
        "[{ITEM}]\n"
        "TYPE=1\n"
        "NODE_NO={INDEX}\n"
        "ANGE=10\n"
        "SCRIPT=UUU\n"
        "[NODE__NO_NAME]\n"
        "{INDEX}={ITEM}"));
    if (m_noteEdit->text().trimmed().isEmpty())
        m_noteEdit->setText(QStringLiteral("按 A 列名称顺序生成节点段与 NODE__NO_NAME 序号映射"));
    refreshIndicesAndPreview();
}

void BatchTemplateDialog::pasteMultiLineItems()
{
    bool ok = false;
    const QString text = QInputDialog::getMultiLineText(
        this, QStringLiteral("批量粘贴 A 列数据"),
        QStringLiteral("每行输入一条名称（可直接从 Excel 复制一列粘贴；如需第二列 {COL2} 可用逗号或 TAB 分隔）："),
        QString(), &ok);
    if (!ok || text.trimmed().isEmpty())
        return;

    m_updating = true;
    m_itemsTable->setRowCount(0);
    m_updating = false;
    const QStringList lines = text.split(QRegularExpression(QStringLiteral("\\r?\\n")), Qt::SkipEmptyParts);
    for (const QString &ln : lines) {
        const QString t = ln.trimmed();
        if (t.isEmpty())
            continue;
        QString c1 = t;
        QString c2;
        int sep = t.indexOf(QLatin1Char('\t'));
        if (sep < 0)
            sep = t.indexOf(QLatin1Char(','));
        if (sep < 0)
            sep = t.indexOf(QLatin1Char('|'));
        if (sep > 0) {
            c1 = t.left(sep).trimmed();
            c2 = t.mid(sep + 1).trimmed();
        }
        if (!c1.isEmpty())
            appendItemRow(c1, c2);
    }
    refreshIndicesAndPreview();
}

void BatchTemplateDialog::loadFromRule(const dep::ConfigModifyRule &rule)
{
    int startVal = 1;
    QString modeVal = QStringLiteral("ini_merge");
    QString conflictVal = QStringLiteral("replace_all");
    QString posVal = QStringLiteral("top");
    QString anchorVal = QStringLiteral("server");
    for (const QString &part : rule.section.split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
        const int eq = part.indexOf(QLatin1Char('='));
        if (eq <= 0)
            continue;
        const QString k = part.left(eq).trimmed().toLower();
        const QString vRaw = part.mid(eq + 1).trimmed();
        const QString v = vRaw.toLower();
        if (k == QStringLiteral("start")) {
            bool ok = false;
            const int n = v.toInt(&ok);
            if (ok)
                startVal = n;
        } else if (k == QStringLiteral("mode")) {
            modeVal = v;
        } else if (k == QStringLiteral("conflict") || k == QStringLiteral("seq")) {
            conflictVal = v;
        } else if (k == QStringLiteral("pos") || k == QStringLiteral("place")) {
            posVal = v;
        } else if (k == QStringLiteral("anchor") || k == QStringLiteral("before")) {
            anchorVal = vRaw;
        }
    }
    m_startSpin->setValue(startVal);
    const int mIdx = m_modeCombo->findData(modeVal);
    m_modeCombo->setCurrentIndex(mIdx >= 0 ? mIdx : 0);
    const int cIdx = m_conflictCombo->findData(conflictVal);
    m_conflictCombo->setCurrentIndex(cIdx >= 0 ? cIdx : 0);
    const int pIdx = m_posCombo->findData(posVal);
    m_posCombo->setCurrentIndex(pIdx >= 0 ? pIdx : 0);
    m_anchorEdit->setText(anchorVal);
    m_noteEdit->setText(rule.note);

    if (rule.key.trimmed().isEmpty() && rule.value.trimmed().isEmpty()) {
        loadDefaultNodeExample();
        return;
    }

    QString tpl = rule.value;
    tpl.replace(QStringLiteral("\\n"), QStringLiteral("\n"));
    m_templateEdit->setPlainText(tpl);

    QString kNorm = rule.key;
    kNorm.replace(QStringLiteral("\\n"), QStringLiteral("\n"));
    const QStringList entries = kNorm.contains(QLatin1Char(';')) || kNorm.contains(QLatin1Char('\n'))
        ? kNorm.split(QRegularExpression(QStringLiteral("[\\n;]")), Qt::SkipEmptyParts)
        : kNorm.split(QLatin1Char(','), Qt::SkipEmptyParts);
    for (const QString &e : entries) {
        const QString t = e.trimmed();
        if (t.isEmpty())
            continue;
        const int bar = t.indexOf(QLatin1Char('|'));
        if (bar > 0)
            appendItemRow(t.left(bar).trimmed(), t.mid(bar + 1).trimmed());
        else
            appendItemRow(t);
    }
    refreshIndicesAndPreview();
}

void BatchTemplateDialog::refreshIndicesAndPreview()
{
    if (m_updating)
        return;
    m_updating = true;
    const int start = m_startSpin->value();
    for (int r = 0; r < m_itemsTable->rowCount(); ++r) {
        if (QTableWidgetItem *it = m_itemsTable->item(r, 0))
            it->setText(QString::number(start + r));
    }
    m_updating = false;

    const dep::ConfigModifyRule cur = buildRule();
    m_previewEdit->setPlainText(
        dep::renderBatchTemplatePreview(cur.section, cur.key, cur.value, m_lastExtractDir, m_planVars));
}

dep::ConfigModifyRule BatchTemplateDialog::buildRule() const
{
    dep::ConfigModifyRule r;
    r.enabled = true;
    r.format = dep::ConfigFileFormat::BatchTemplate;
    r.action = dep::ConfigModifyAction::SetOrAdd;
    const QString mode = m_modeCombo ? m_modeCombo->currentData().toString() : QStringLiteral("ini_merge");
    const QString conflict = m_conflictCombo ? m_conflictCombo->currentData().toString() : QStringLiteral("replace_all");
    const QString pos = m_posCombo ? m_posCombo->currentData().toString() : QStringLiteral("top");
    QString anchor = m_anchorEdit ? m_anchorEdit->text().trimmed() : QString();
    if (anchor.startsWith(QLatin1Char('[')) && anchor.endsWith(QLatin1Char(']')) && anchor.size() >= 2)
        anchor = anchor.mid(1, anchor.size() - 2).trimmed();
    r.section = QStringLiteral("start=%1;mode=%2;conflict=%3;pos=%4")
                    .arg(m_startSpin->value())
                    .arg(mode, conflict, pos);
    if ((pos == QStringLiteral("before") || pos == QStringLiteral("replace_before")) && !anchor.isEmpty())
        r.section += QStringLiteral(";anchor=%1").arg(anchor);

    QStringList items;
    for (int row = 0; row < m_itemsTable->rowCount(); ++row) {
        const QString c1 = m_itemsTable->item(row, 1) ? m_itemsTable->item(row, 1)->text().trimmed() : QString();
        const QString c2 = m_itemsTable->item(row, 2) ? m_itemsTable->item(row, 2)->text().trimmed() : QString();
        if (c1.isEmpty())
            continue;
        items.append(c2.isEmpty() ? c1 : (c1 + QLatin1Char('|') + c2));
    }
    r.key = items.join(QLatin1Char(';'));
    r.value = m_templateEdit->toPlainText();
    r.note = m_noteEdit->text().trimmed();
    return r;
}

} // namespace tw
