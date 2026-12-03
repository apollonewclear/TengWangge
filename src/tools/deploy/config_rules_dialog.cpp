#include "tools/deploy/config_rules_dialog.h"

#include "shell/frozen_views.h"
#include "shell/page_chrome.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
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
    QPushButton *diffBtn = ui::makeActionButton(QStringLiteral("预览修改差异 (Diff)"), QStringLiteral("compare"));
    toolRow->addWidget(addCommentBtn);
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
        preview = QStringLiteral("落盘预览：%1%2%3 = %4").arg(cmtPrefix, sec, expKey, expVal);
    } else if (r.format == dep::ConfigFileFormat::KeyValue) {
        preview = QStringLiteral("落盘预览：%1%2 = %3").arg(cmtPrefix, expKey, expVal);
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
    QMessageBox::information(this, QStringLiteral("导入完成"),
                             QStringLiteral("成功导入 %1 条配置修改规则（解码方式：%2）。")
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

    auto *split = new QSplitter(Qt::Horizontal);
    auto *leftBox = new QWidget;
    auto *lLay = new QVBoxLayout(leftBox);
    lLay->setContentsMargins(0, 0, 0, 0);
    lLay->addWidget(ui::makeLabel(QStringLiteral("修改前（原文件）"), "paneTitle"));
    lLay->addWidget(makePreviewEditor(prev.beforeText, oldDiffLines, QColor(0xff, 0xeb, 0xee)), 1);

    auto *rightBox = new QWidget;
    auto *rLay = new QVBoxLayout(rightBox);
    rLay->setContentsMargins(0, 0, 0, 0);
    rLay->addWidget(ui::makeLabel(QStringLiteral("修改后（预计落盘）"), "paneTitle"));
    rLay->addWidget(makePreviewEditor(prev.afterText, newDiffLines, QColor(0xe8, 0xf5, 0xe9)), 1);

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

} // namespace tw
