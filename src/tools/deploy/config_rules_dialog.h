#pragma once

#include "tools/deploy/deploy_engine.h"

#include <QDialog>
#include <QMap>
#include <QStringList>
#include <QVector>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QSpinBox;

namespace tw {

class FrozenColumnTableWidget;

// 配置修改规则清单编辑弹窗：
// 采用“上方规则总览表 + 下方动态结构化表单（含实时落盘预览）”联动设计；
// 支持 INI/KV/Hosts(IP+TAB+主机名)/文本/正则/插入注释行、从原文件读取键、CSV 导入导出及并排 Diff 预览。
class ConfigRulesDialog : public QDialog
{
    Q_OBJECT

public:
    ConfigRulesDialog(const QString &targetFilePath,
                      const QVector<dep::ConfigModifyRule> &rules,
                      const QString &lastExtractDir,
                      const QVector<dep::PlanVariable> &planVars,
                      QWidget *parent = nullptr,
                      const QString &runAsUser = QString(),
                      const QString &runAsPassword = QString(),
                      const QString &fileEncoding = QString());

    QVector<dep::ConfigModifyRule> rules() const;

    // 独立静态入口：在任意页面直接弹出“修改前 vs 修改后”并排 Diff 预览。
    static void showDiffPreview(const QString &targetFilePath,
                                const QVector<dep::ConfigModifyRule> &rules,
                                const QString &lastExtractDir,
                                const QVector<dep::PlanVariable> &planVars,
                                QWidget *parent = nullptr,
                                const QString &runAsUser = QString(),
                                const QString &runAsPassword = QString(),
                                const QString &fileEncoding = QString());

private:
    void rebuildTable();
    void loadRuleIntoForm(int row);
    dep::ConfigModifyRule ruleFromForm() const;
    void applyFormToCurrentRow();
    void addRuleFromForm();
    void addQuickCommentRule();
    void openBatchTemplateWizard();
    void moveCurrentRow(int delta);
    void updateFormFieldLabels();
    void updateRulePreview();
    void importKeysFromTargetFile();
    void importCsv();
    void exportCsv();
    void previewDiff();

    QString m_targetFilePath;
    QString m_lastExtractDir;
    QVector<dep::PlanVariable> m_planVars;
    QString m_runAsUser;
    QString m_runAsPassword;
    QString m_fileEncoding;
    QVector<dep::ConfigModifyRule> m_rules;
    int m_currentRow = -1;
    bool m_loadingUi = false;

    FrozenColumnTableWidget *m_table = nullptr;
    QComboBox *m_csvEncodingCombo = nullptr;
    QComboBox *m_formatCombo = nullptr;
    QComboBox *m_actionCombo = nullptr;
    QCheckBox *m_enabledCheck = nullptr;
    QLabel *m_secLabel = nullptr;
    QLineEdit *m_secEdit = nullptr;
    QLabel *m_keyLabel = nullptr;
    QLineEdit *m_keyEdit = nullptr;
    QLabel *m_valLabel = nullptr;
    QLineEdit *m_valEdit = nullptr;
    QLabel *m_commentLabel = nullptr;
    QLineEdit *m_commentEdit = nullptr;
    QLineEdit *m_noteEdit = nullptr;
    QLabel *m_rulePreviewLbl = nullptr;
};

// 方案级环境变量管理弹窗（支持 ${KEY} 跨步骤与多配置文件联动复用，展示跨文件引用位置）。
class PlanVariablesDialog : public QDialog
{
    Q_OBJECT

public:
    explicit PlanVariablesDialog(const QVector<dep::PlanVariable> &vars,
                                 const QMap<QString, QStringList> &usageMap = {},
                                 QWidget *parent = nullptr);

    QVector<dep::PlanVariable> variables() const;

private:
    void appendVarRow(const dep::PlanVariable &var);

    QMap<QString, QStringList> m_usageMap;
    FrozenColumnTableWidget *m_table = nullptr;
};

// 全方案「配置修改」总表单弹窗：
// 集中查看、筛选、内联编辑当前方案全部「配置修改」步骤及其所有规则，
// 并支持一键导出总 CSV、一键导入总 CSV（合并更新或替换全部）与导出空白示例模板。
class AllConfigsDialog : public QDialog
{
    Q_OBJECT

public:
    explicit AllConfigsDialog(const QVector<dep::MasterConfigRow> &rows, QWidget *parent = nullptr);

    QVector<dep::MasterConfigRow> rows() const;

private:
    void appendRow(const dep::MasterConfigRow &row);
    void populateTable(const QVector<dep::MasterConfigRow> &rows);
    void refreshFileFilterAndStats();
    void applyFilters();
    void importMasterCsv();
    void exportMasterCsv();
    void exportTemplateCsv();

    FrozenColumnTableWidget *m_table = nullptr;
    QComboBox *m_csvEncodingCombo = nullptr;
    QComboBox *m_fileFilterCombo = nullptr;
    QLineEdit *m_searchEdit = nullptr;
    QLabel *m_statsLabel = nullptr;
    bool m_updatingFilter = false;
};

// 批量模板生成表单弹窗：
// 左侧填写 A 列清单数据（支持批量粘贴多行、自动按顺序编号），右侧编辑固定/变量配置模板（{ITEM}/{INDEX}/{COL2}），
// 右下方实时预览最终展开的配置内容（支持 INI 按节合并写入或纯文本块逐项追加）。
class BatchTemplateDialog : public QDialog
{
    Q_OBJECT

public:
    BatchTemplateDialog(const dep::ConfigModifyRule &initialRule,
                        const QString &lastExtractDir,
                        const QVector<dep::PlanVariable> &planVars,
                        QWidget *parent = nullptr);

    dep::ConfigModifyRule buildRule() const;

private:
    void loadFromRule(const dep::ConfigModifyRule &rule);
    void appendItemRow(const QString &col1, const QString &col2 = QString());
    void refreshIndicesAndPreview();
    void loadDefaultNodeExample();
    void pasteMultiLineItems();

    QString m_lastExtractDir;
    QVector<dep::PlanVariable> m_planVars;
    QSpinBox *m_startSpin = nullptr;
    QComboBox *m_modeCombo = nullptr;
    QComboBox *m_conflictCombo = nullptr;
    QComboBox *m_posCombo = nullptr;
    QLineEdit *m_anchorEdit = nullptr;
    FrozenColumnTableWidget *m_itemsTable = nullptr;
    QPlainTextEdit *m_templateEdit = nullptr;
    QPlainTextEdit *m_previewEdit = nullptr;
    QLineEdit *m_noteEdit = nullptr;
    bool m_updating = false;
};

} // namespace tw
