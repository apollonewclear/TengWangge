#pragma once

#include "tools/deploy/deploy_engine.h"

#include <QDialog>
#include <QVector>

class QCheckBox;
class QComboBox;
class QLineEdit;
class QSpinBox;

namespace tw {

class FrozenColumnTableWidget;

// 方案级数据库连接（数据源）管理弹窗：
// 支持达梦 DM8 (disql)、人大金仓 (ksql)、Shell/disql 包装脚本、SQLite3 与自定义 CLI 模板。
// 密码输入框使用 * 防窥，且仅保存在会话内存中，绝不持久化写入 plans.json。
class DbProfilesDialog : public QDialog
{
    Q_OBJECT

public:
    DbProfilesDialog(const QVector<dep::DbConnectionProfile> &profiles,
                     const QVector<dep::PlanVariable> &planVars,
                     QWidget *parent = nullptr);

    QVector<dep::DbConnectionProfile> profiles() const;

private:
    void rebuildTable();
    void loadProfileIntoEditor(int row);
    void saveCurrentEditor();
    void updateEngineFieldHints();
    void testCurrentProfile();

    QVector<dep::DbConnectionProfile> m_profiles;
    QVector<dep::PlanVariable> m_planVars;
    int m_currentRow = -1;
    bool m_loadingUi = false;

    FrozenColumnTableWidget *m_table = nullptr;
    QLineEdit *m_nameEdit = nullptr;
    QComboBox *m_engineCombo = nullptr;
    QLineEdit *m_hostEdit = nullptr;
    QSpinBox *m_portSpin = nullptr;
    QLineEdit *m_dbEdit = nullptr;
    QLineEdit *m_userEdit = nullptr;
    QLineEdit *m_pwdEdit = nullptr;
    QLineEdit *m_clientEdit = nullptr;
    QComboBox *m_charsetCombo = nullptr;
    QLineEdit *m_customTmplEdit = nullptr;
};

// 批量 SQL / Shell 脚本编排弹窗：
// 支持单选或整目录自动自然排序导入 .sql/.sh、上移下移、高危 SQL 风险标记、配对回退脚本与执行后 SQL 断言校验。
class SqlStepConfigDialog : public QDialog
{
    Q_OBJECT

public:
    SqlStepConfigDialog(const dep::DeployStep &step,
                        const QString &lastExtractDir,
                        const QVector<dep::PlanVariable> &planVars,
                        QWidget *parent = nullptr);

    QVector<dep::SqlScriptItem> sqlScripts() const;
    bool sqlExpandVars() const;
    bool sqlStopOnError() const;
    QString sqlRollbackScript() const;
    QString sqlVerifyQuery() const;
    QString sqlVerifyExpected() const;
    QString shellArgs() const;

private:
    void appendScriptRow(const dep::SqlScriptItem &item);
    void addScriptFiles();
    void scanScriptDir();
    void moveRow(int delta);
    void previewSelectedScript();

    QString m_lastExtractDir;
    QVector<dep::PlanVariable> m_planVars;

    FrozenColumnTableWidget *m_table = nullptr;
    QCheckBox *m_expandVarsCheck = nullptr;
    QCheckBox *m_stopOnErrorCheck = nullptr;
    QLineEdit *m_rollbackEdit = nullptr;
    QLineEdit *m_verifyQueryEdit = nullptr;
    QLineEdit *m_verifyExpectedEdit = nullptr;
    QLineEdit *m_shellArgsEdit = nullptr;
};

} // namespace tw
