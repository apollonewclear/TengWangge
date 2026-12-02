#include "tools/deploy/config_rules_dialog.h"

#include "shell/frozen_views.h"
#include "shell/page_chrome.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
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

QComboBox *makeFormatCombo(dep::ConfigFileFormat current)
{
    auto *cb = new QComboBox;
    cb->addItem(QStringLiteral("INI / CONF"), static_cast<int>(dep::ConfigFileFormat::Ini));
    cb->addItem(QStringLiteral("Key=Value"), static_cast<int>(dep::ConfigFileFormat::KeyValue));
    cb->addItem(QStringLiteral("文本替换"), static_cast<int>(dep::ConfigFileFormat::TextReplace));
    cb->addItem(QStringLiteral("正则替换"), static_cast<int>(dep::ConfigFileFormat::RegexReplace));
    const int idx = cb->findData(static_cast<int>(current));
    if (idx >= 0)
        cb->setCurrentIndex(idx);
    return cb;
}

QComboBox *makeActionCombo(dep::ConfigModifyAction current)
{
    auto *cb = new QComboBox;
    cb->addItem(QStringLiteral("修改/新增"), static_cast<int>(dep::ConfigModifyAction::SetOrAdd));
    cb->addItem(QStringLiteral("仅修改已有"), static_cast<int>(dep::ConfigModifyAction::UpdateOnly));
    cb->addItem(QStringLiteral("删除项"), static_cast<int>(dep::ConfigModifyAction::DeleteKey));
    const int idx = cb->findData(static_cast<int>(current));
    if (idx >= 0)
        cb->setCurrentIndex(idx);
    return cb;
}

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

} // namespace

// ============================================================================
// ConfigRulesDialog
// ============================================================================

ConfigRulesDialog::ConfigRulesDialog(const QString &targetFilePath,
                                     const QVector<dep::ConfigModifyRule> &rules,
                                     const QString &lastExtractDir,
                                     const QVector<dep::PlanVariable> &planVars,
                                     QWidget *parent)
    : QDialog(parent)
    , m_targetFilePath(targetFilePath)
    , m_lastExtractDir(lastExtractDir)
    , m_planVars(planVars)
{
    setWindowTitle(QStringLiteral("配置修改规则清单"));
    resize(920, 540);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(10, 10, 10, 10);
    root->setSpacing(6);

    QLabel *targetLbl = ui::makeLabel(
        QStringLiteral("目标配置文件：%1（规则值支持 ${VAR} 方案变量与 ${EXTRACT_DIR}）")
            .arg(targetFilePath.isEmpty() ? QStringLiteral("（尚未填写）") : targetFilePath),
        "code");
    targetLbl->setWordWrap(false);
    root->addWidget(targetLbl);

    auto *toolRow = new QHBoxLayout;
    toolRow->setContentsMargins(0, 0, 0, 0);
    toolRow->setSpacing(6);
    QPushButton *addBtn = ui::makeActionButton(QStringLiteral("新增规则"), QStringLiteral("add"));
    QPushButton *readBtn = ui::makeActionButton(QStringLiteral("从原文件读取键"), QStringLiteral("search"));
    readBtn->setToolTip(QStringLiteral("读取目标配置文件现有的 [Section] 与键名，点选导入避免手打出错"));
    QPushButton *insertVarBtn = ui::makeActionButton(QStringLiteral("插入变量"), QStringLiteral("settings"));
    insertVarBtn->setToolTip(QStringLiteral("将方案级共享变量 ${VAR} 填入当前选中行的目标值，保证多配置文件值一致"));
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
                int row = m_table->currentRow();
                if (row < 0) {
                    appendRuleRow(dep::ConfigModifyRule{});
                    row = m_table->rowCount() - 1;
                }
                QTableWidgetItem *it = m_table->item(row, 5);
                if (!it) {
                    it = new QTableWidgetItem;
                    m_table->setItem(row, 5, it);
                }
                const QString cur = it->text();
                it->setText(cur.isEmpty() ? token : (cur + token));
                m_table->setCurrentCell(row, 5);
            });
        }
    }
    insertVarBtn->setMenu(varMenu);
    QPushButton *delBtn = ui::makeActionButton(QStringLiteral("删除选中"), QStringLiteral("delete"));
    QPushButton *impCsvBtn = new QPushButton(QStringLiteral("导入 CSV"));
    QPushButton *expCsvBtn = new QPushButton(QStringLiteral("导出 CSV"));
    QPushButton *diffBtn = ui::makeActionButton(QStringLiteral("预览修改差异 (Diff)"), QStringLiteral("compare"));
    toolRow->addWidget(addBtn);
    toolRow->addWidget(readBtn);
    toolRow->addWidget(insertVarBtn);
    toolRow->addWidget(delBtn);
    toolRow->addSpacing(6);
    toolRow->addWidget(impCsvBtn);
    toolRow->addWidget(expCsvBtn);
    toolRow->addStretch(1);
    toolRow->addWidget(diffBtn);
    root->addLayout(toolRow);

    m_table = new FrozenColumnTableWidget(2);
    ui::configureDataTable(m_table,
                           {QStringLiteral("启用"),
                            QStringLiteral("格式"),
                            QStringLiteral("动作"),
                            QStringLiteral("节 [Section] / 查找模式"),
                            QStringLiteral("键名 (Key)"),
                            QStringLiteral("目标值 (支持 ${VAR})"),
                            QStringLiteral("备注")});
    m_table->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::SelectedClicked
                             | QAbstractItemView::EditKeyPressed);
    m_table->setColumnWidth(0, 48);
    m_table->setColumnWidth(1, 108);
    m_table->setColumnWidth(2, 104);
    m_table->setColumnWidth(3, 170);
    m_table->setColumnWidth(4, 150);
    m_table->setColumnWidth(5, 190);
    m_table->setColumnWidth(6, 140);
    m_table->syncFrozenColumns();
    root->addWidget(m_table, 1);

    for (const dep::ConfigModifyRule &r : rules)
        appendRuleRow(r);

    auto *btnRow = new QHBoxLayout;
    btnRow->addStretch(1);
    QPushButton *cancelBtn = new QPushButton(QStringLiteral("取消"));
    QPushButton *okBtn = ui::makeActionButton(QStringLiteral("确定保存规则"), QStringLiteral("save"));
    btnRow->addWidget(cancelBtn);
    btnRow->addWidget(okBtn);
    root->addLayout(btnRow);

    connect(addBtn, &QPushButton::clicked, this, [this]() {
        appendRuleRow(dep::ConfigModifyRule{});
    });
    connect(readBtn, &QPushButton::clicked, this, &ConfigRulesDialog::importKeysFromTargetFile);
    connect(delBtn, &QPushButton::clicked, this, [this]() {
        const int r = m_table->currentRow();
        if (r >= 0)
            m_table->removeRow(r);
    });
    connect(impCsvBtn, &QPushButton::clicked, this, &ConfigRulesDialog::importCsv);
    connect(expCsvBtn, &QPushButton::clicked, this, &ConfigRulesDialog::exportCsv);
    connect(diffBtn, &QPushButton::clicked, this, &ConfigRulesDialog::previewDiff);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    connect(okBtn, &QPushButton::clicked, this, &QDialog::accept);
}

void ConfigRulesDialog::appendRuleRow(const dep::ConfigModifyRule &rule)
{
    const int row = m_table->rowCount();
    m_table->insertRow(row);
    m_table->setRowHeight(row, 28);

    auto *chkItem = new QTableWidgetItem;
    chkItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
    chkItem->setCheckState(rule.enabled ? Qt::Checked : Qt::Unchecked);
    m_table->setItem(row, 0, chkItem);

    m_table->setCellWidget(row, 1, makeFormatCombo(rule.format));
    m_table->setCellWidget(row, 2, makeActionCombo(rule.action));
    m_table->setItem(row, 3, new QTableWidgetItem(rule.section));
    m_table->setItem(row, 4, new QTableWidgetItem(rule.key));
    m_table->setItem(row, 5, new QTableWidgetItem(rule.value));
    m_table->setItem(row, 6, new QTableWidgetItem(rule.note));
}

QVector<dep::ConfigModifyRule> ConfigRulesDialog::rules() const
{
    QVector<dep::ConfigModifyRule> out;
    out.reserve(m_table->rowCount());
    for (int r = 0; r < m_table->rowCount(); ++r) {
        dep::ConfigModifyRule rule;
        if (QTableWidgetItem *ci = m_table->item(r, 0))
            rule.enabled = (ci->checkState() == Qt::Checked);
        if (auto *fc = qobject_cast<QComboBox *>(m_table->cellWidget(r, 1)))
            rule.format = static_cast<dep::ConfigFileFormat>(fc->currentData().toInt());
        if (auto *ac = qobject_cast<QComboBox *>(m_table->cellWidget(r, 2)))
            rule.action = static_cast<dep::ConfigModifyAction>(ac->currentData().toInt());
        if (QTableWidgetItem *it = m_table->item(r, 3))
            rule.section = it->text();
        if (QTableWidgetItem *it = m_table->item(r, 4))
            rule.key = it->text();
        if (QTableWidgetItem *it = m_table->item(r, 5))
            rule.value = it->text();
        if (QTableWidgetItem *it = m_table->item(r, 6))
            rule.note = it->text();
        out.append(rule);
    }
    return out;
}

void ConfigRulesDialog::importKeysFromTargetFile()
{
    const QString resolved = dep::resolveStepPath(m_targetFilePath, m_lastExtractDir, m_planVars);
    QString err;
    const QVector<dep::ConfigKeyEntry> keys = dep::inspectConfigFileKeys(resolved, &err);
    if (keys.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("读取配置文件"),
                                 err.isEmpty() ? QStringLiteral("未在文件中解析到可导入的键值对：%1").arg(resolved) : err);
        return;
    }

    QDialog pickDlg(this);
    pickDlg.setWindowTitle(QStringLiteral("勾选要导入修改的配置项"));
    pickDlg.resize(560, 420);
    auto *vl = new QVBoxLayout(&pickDlg);
    vl->addWidget(ui::makeLabel(QStringLiteral("已解析 %1 个配置项，请勾选要加入规则表的项：").arg(keys.size()), "hint"));
    auto *list = new QListWidget;
    for (const dep::ConfigKeyEntry &e : keys) {
        const QString label = e.section.isEmpty()
            ? QStringLiteral("%1 = %2").arg(e.key, e.currentValue)
            : QStringLiteral("[%1] %2 = %3").arg(e.section, e.key, e.currentValue);
        auto *it = new QListWidgetItem(label, list);
        it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
        it->setCheckState(Qt::Unchecked);
    }
    vl->addWidget(list, 1);
    auto *bl = new QHBoxLayout;
    bl->addStretch(1);
    QPushButton *cancelB = new QPushButton(QStringLiteral("取消"));
    QPushButton *okB = ui::makeActionButton(QStringLiteral("导入所选项"), QStringLiteral("add"));
    bl->addWidget(cancelB);
    bl->addWidget(okB);
    vl->addLayout(bl);
    connect(cancelB, &QPushButton::clicked, &pickDlg, &QDialog::reject);
    connect(okB, &QPushButton::clicked, &pickDlg, &QDialog::accept);

    if (pickDlg.exec() != QDialog::Accepted)
        return;

    for (int i = 0; i < list->count() && i < keys.size(); ++i) {
        if (list->item(i)->checkState() == Qt::Checked) {
            const dep::ConfigKeyEntry &e = keys.at(i);
            dep::ConfigModifyRule rule;
            rule.enabled = true;
            rule.format = e.section.isEmpty() ? dep::ConfigFileFormat::KeyValue : dep::ConfigFileFormat::Ini;
            rule.action = dep::ConfigModifyAction::SetOrAdd;
            rule.section = e.section;
            rule.key = e.key;
            rule.value = e.currentValue;
            appendRuleRow(rule);
        }
    }
}

void ConfigRulesDialog::importCsv()
{
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("导入配置规则 CSV"), QString(), QStringLiteral("CSV 文件 (*.csv);;所有文件 (*)"));
    if (path.isEmpty())
        return;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return;
    QTextStream ts(&f);
    ts.setCodec("UTF-8");
    bool first = true;
    while (!ts.atEnd()) {
        const QString line = ts.readLine();
        if (line.trimmed().isEmpty())
            continue;
        if (first && (line.startsWith(QStringLiteral("format,")) || line.startsWith(QStringLiteral("格式,")))) {
            first = false;
            continue;
        }
        first = false;
        const QStringList cols = line.split(QLatin1Char(','));
        if (cols.size() < 4)
            continue;
        dep::ConfigModifyRule r;
        r.enabled = true;
        r.format = static_cast<dep::ConfigFileFormat>(qBound(0, cols.at(0).trimmed().toInt(), 3));
        r.action = static_cast<dep::ConfigModifyAction>(qBound(0, cols.at(1).trimmed().toInt(), 2));
        r.section = cols.at(2).trimmed();
        r.key = cols.at(3).trimmed();
        if (cols.size() >= 5)
            r.value = cols.at(4).trimmed();
        if (cols.size() >= 6)
            r.note = cols.at(5).trimmed();
        appendRuleRow(r);
    }
}

void ConfigRulesDialog::exportCsv()
{
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("导出配置规则 CSV"), QStringLiteral("config_rules.csv"),
        QStringLiteral("CSV 文件 (*.csv);;所有文件 (*)"));
    if (path.isEmpty())
        return;
    QSaveFile sf(path);
    if (!sf.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return;
    QTextStream ts(&sf);
    ts.setCodec("UTF-8");
    ts << "format,action,section,key,value,note\n";
    for (const dep::ConfigModifyRule &r : rules()) {
        ts << static_cast<int>(r.format) << ','
           << static_cast<int>(r.action) << ','
           << r.section << ','
           << r.key << ','
           << r.value << ','
           << r.note << '\n';
    }
    sf.commit();
}

void ConfigRulesDialog::previewDiff()
{
    showDiffPreview(m_targetFilePath, rules(), m_lastExtractDir, m_planVars, this);
}

void ConfigRulesDialog::showDiffPreview(const QString &targetFilePath,
                                        const QVector<dep::ConfigModifyRule> &rules,
                                        const QString &lastExtractDir,
                                        const QVector<dep::PlanVariable> &planVars,
                                        QWidget *parent)
{
    const dep::ConfigPreviewResult prev = dep::previewConfigModification(
        targetFilePath, rules, lastExtractDir, planVars);
    if (!prev.ok) {
        QMessageBox::warning(parent, QStringLiteral("配置修改预览失败"), prev.error);
        return;
    }

    const QStringList beforeLines = prev.beforeText.split(QLatin1Char('\n'));
    const QStringList afterLines = prev.afterText.split(QLatin1Char('\n'));
    QSet<int> diffBefore;
    QSet<int> diffAfter;
    const int maxN = qMax(beforeLines.size(), afterLines.size());
    for (int i = 0; i < maxN; ++i) {
        const QString b = (i < beforeLines.size()) ? beforeLines.at(i) : QString();
        const QString a = (i < afterLines.size()) ? afterLines.at(i) : QString();
        if (b != a) {
            if (i < beforeLines.size())
                diffBefore.insert(i);
            if (i < afterLines.size())
                diffAfter.insert(i);
        }
    }

    QDialog dlg(parent);
    dlg.setWindowTitle(QStringLiteral("配置修改 Diff 预览（内存中推演，尚未落盘）"));
    dlg.resize(960, 560);
    auto *vl = new QVBoxLayout(&dlg);
    vl->setContentsMargins(10, 10, 10, 10);
    vl->setSpacing(6);

    const QString summary = prev.changeDetails.isEmpty()
        ? QStringLiteral("推演完成：文件内容无变化")
        : QStringLiteral("推演成功（共生效 %1 条规则）：%2")
              .arg(prev.appliedRuleCount)
              .arg(prev.changeDetails.join(QStringLiteral("；")));
    QLabel *sumLbl = ui::makeLabel(summary, "hint");
    sumLbl->setWordWrap(true);
    vl->addWidget(sumLbl);

    QSplitter *split = ui::makeSplitter(Qt::Horizontal, &dlg);
    auto wrap = [](const QString &title, QPlainTextEdit *ed) {
        auto *w = new QWidget;
        auto *l = new QVBoxLayout(w);
        l->setContentsMargins(0, 0, 0, 0);
        l->setSpacing(3);
        l->addWidget(ui::makeLabel(title, "paneTitle"));
        l->addWidget(ed, 1);
        return w;
    };
    split->addWidget(wrap(QStringLiteral("修改前（当前磁盘文件）"),
                          makePreviewEditor(prev.beforeText, diffBefore, QColor(0xfd, 0xe8, 0xe8))));
    split->addWidget(wrap(QStringLiteral("修改后（推演结果）"),
                          makePreviewEditor(prev.afterText, diffAfter, QColor(0xe6, 0xf7, 0xec))));
    vl->addWidget(split, 1);

    auto *bl = new QHBoxLayout;
    bl->addStretch(1);
    QPushButton *closeBtn = new QPushButton(QStringLiteral("关闭"));
    bl->addWidget(closeBtn);
    vl->addLayout(bl);
    connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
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
