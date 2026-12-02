#pragma once

#include "tools/deploy/deploy_engine.h"

#include <QDialog>
#include <QMap>
#include <QStringList>
#include <QVector>

namespace tw {

class FrozenColumnTableWidget;

// 配置修改规则清单编辑弹窗：
// 支持表格式批量维护 INI/KV/文本/正则规则、从原文件读取键点选、CSV 导入导出及执行前并排 Diff 预览。
class ConfigRulesDialog : public QDialog
{
    Q_OBJECT

public:
    ConfigRulesDialog(const QString &targetFilePath,
                      const QVector<dep::ConfigModifyRule> &rules,
                      const QString &lastExtractDir,
                      const QVector<dep::PlanVariable> &planVars,
                      QWidget *parent = nullptr);

    QVector<dep::ConfigModifyRule> rules() const;

    // 独立静态入口：在任意页面直接弹出“修改前 vs 修改后”并排 Diff 预览。
    static void showDiffPreview(const QString &targetFilePath,
                                const QVector<dep::ConfigModifyRule> &rules,
                                const QString &lastExtractDir,
                                const QVector<dep::PlanVariable> &planVars,
                                QWidget *parent = nullptr);

private:
    void appendRuleRow(const dep::ConfigModifyRule &rule);
    void importKeysFromTargetFile();
    void importCsv();
    void exportCsv();
    void previewDiff();

    QString m_targetFilePath;
    QString m_lastExtractDir;
    QVector<dep::PlanVariable> m_planVars;
    FrozenColumnTableWidget *m_table = nullptr;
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

} // namespace tw
