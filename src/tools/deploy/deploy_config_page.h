#pragma once

#include "core/platform_services.h"
#include "core/task_runner.h"
#include "tools/deploy/archive_tree_dialog.h"
#include "tools/deploy/deploy_engine.h"

#include <QMutex>
#include <QVector>
#include <QWidget>
#include <optional>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;
class QTreeWidgetItem;

namespace tw {

class FrozenColumnTableWidget;
class FrozenColumnTreeWidget;

// 部署流程可视化配置页（支持两层及任意多层嵌套：大流程/流程组 -> 子流程组 / 子步骤）：
// 左侧多方案管理 + 右侧树形多级流程编排 + 底部动态属性编辑卡片。
class DeployConfigPage : public QWidget
{
    Q_OBJECT

public:
    explicit DeployConfigPage(const ToolServices &services, QWidget *parent = nullptr);

    void reloadPlans();
    bool loadSamplePlan();
    bool revertSamplePlan();
    bool copySelectedStep();
    bool pasteStep();
    void abort();
    const QVector<dep::DeployPlan> &plans() const { return m_plans; }
    int currentPlanIndex() const { return m_currentPlanIdx; }

signals:
    void plansChanged(const QVector<dep::DeployPlan> &plans, int currentPlanIdx);

private:
    dep::DeployStep *stepAtPath(const QVector<int> &path);
    QVector<dep::DeployStep> *parentVectorAtPath(const QVector<int> &path, int *outIndex);
    QVector<int> pathFromItem(const QTreeWidgetItem *item) const;
    QTreeWidgetItem *findItemByPath(const QVector<int> &path) const;

    void rebuildPlanTable();
    void selectPlan(int planIndex);
    void rebuildStepTree();
    void populateTreeNodes(QTreeWidgetItem *parentItem, const QVector<dep::DeployStep> &nodes,
                           const QVector<int> &parentPath, const QString &prefixNo);
    void loadStepIntoEditor(const QVector<int> &path);
    void updateEditorVisibility();
    void updatePreviewLabel();

    void addPlan();
    void deletePlan();
    void importPlan();
    void exportPlan();
    void savePlanMeta();
    void editPlanVariables();
    void editDbProfiles();
    void editAllConfigsSheet();
    void editConfigRules();
    void previewConfigDiff();
    void editSqlScripts();
    void updatePlanVarsButtonText();
    void updateDbProfilesButtonText();
    void updateAllConfigsButtonText();
    void updateConfigRulesButtonText();
    void updateSqlScriptsButtonText();
    void rebuildDbProfileCombo();

    void addTopGroup();
    void addChildGroup();
    void addChildStep();
    void saveCurrentStep();
    void moveStep(int delta);
    void deleteStep();
    void updateRunAsPasswordState();
    QString currentRunAsUserValue() const;
    void browseSource();
    void browseTarget();
    void setAsyncButtonsEnabled(bool enabled);
    void inspectCurrentArchiveFromCache();
    void openArchivePreviewDialog();
    void extractCurrentArchiveNow();
    void cleanCurrentExtractDir();
    void showExtractedSourceDialog();
    QString currentLastExtractDir() const;
    void persistAndNotify(const QString &statusMsg);

    enum class AsyncTaskKind
    {
        None,
        Extract,
        Clean,
        InspectPreview,
        InspectPick
    };

    ToolServices m_services;
    TaskRunner *m_runner = nullptr;
    AsyncTaskKind m_taskKind = AsyncTaskKind::None;
    QMutex m_asyncMutex;
    QString m_pendingPreviewPath;
    QString m_pendingPreviewDst;
    dep::ArchiveInspectResult m_pendingPreviewRes;
    ArchiveTreeDialog::Mode m_pendingPickMode = ArchiveTreeDialog::Mode::PickDirectory;
    QVector<ArchiveTreeDialog::Source> m_pendingPickSources;
    QString m_pendingCleanDir;

    QVector<dep::DeployPlan> m_plans;
    int m_currentPlanIdx = -1;
    QVector<int> m_currentStepPath;
    bool m_loadingUi = false;
    QString m_cachedInspectPath;
    dep::ArchiveInspectResult m_cachedInspect;

    QString m_preSamplePlanId;
    bool m_sampleLoaded = false;
    std::optional<dep::DeployStep> m_clipboardStep;
    QPushButton *m_revertSampleBtn = nullptr;
    QPushButton *m_pasteStepBtn = nullptr;
    FrozenColumnTableWidget *m_planTable = nullptr;
    QLineEdit *m_planNameEdit = nullptr;
    QCheckBox *m_stopOnErrorCheck = nullptr;
    QCheckBox *m_autoBackupCheck = nullptr;
    QPushButton *m_planVarsBtn = nullptr;
    QPushButton *m_dbProfilesBtn = nullptr;
    QPushButton *m_allConfigsBtn = nullptr;
    FrozenColumnTreeWidget *m_stepTree = nullptr;

    QComboBox *m_stepTypeCombo = nullptr;
    QLineEdit *m_stepNameEdit = nullptr;
    QCheckBox *m_stepEnabledCheck = nullptr;
    QCheckBox *m_stepOverwriteCheck = nullptr;
    QLabel *m_errorPolicyLabel = nullptr;
    QComboBox *m_errorPolicyCombo = nullptr;
    QLabel *m_srcLabel = nullptr;
    QLineEdit *m_srcEdit = nullptr;
    QPushButton *m_browseSrcBtn = nullptr;
    QPushButton *m_inspectArchiveBtn = nullptr;
    QPushButton *m_extractNowBtn = nullptr;
    QPushButton *m_cleanExtractBtn = nullptr;
    QPushButton *m_insertVarBtn = nullptr;
    QLabel *m_dstLabel = nullptr;
    QLineEdit *m_dstEdit = nullptr;
    QPushButton *m_browseDstBtn = nullptr;
    QLabel *m_dirModeLabel = nullptr;
    QComboBox *m_dirModeCombo = nullptr;
    QPushButton *m_editRulesBtn = nullptr;
    QPushButton *m_previewDiffBtn = nullptr;
    QLabel *m_cfgEncodingLabel = nullptr;
    QComboBox *m_cfgEncodingCombo = nullptr;
    QVector<dep::ConfigModifyRule> m_editingConfigRules;
    QLabel *m_dbProfileLabel = nullptr;
    QComboBox *m_dbProfileCombo = nullptr;
    QPushButton *m_editSqlScriptsBtn = nullptr;
    QVector<dep::SqlScriptItem> m_editingSqlScripts;
    bool m_editingSqlExpandVars = false;
    bool m_editingSqlStopOnError = true;
    QString m_editingSqlRollback;
    QString m_editingSqlVerifyQuery;
    QString m_editingSqlVerifyExpected;
    QString m_editingShellArgs;
    QLabel *m_runAsUserLabel = nullptr;
    QComboBox *m_runAsUserCombo = nullptr;
    QLabel *m_runAsPwdLabel = nullptr;
    QLineEdit *m_runAsPwdEdit = nullptr;
    QLineEdit *m_noteEdit = nullptr;
    QLabel *m_previewLabel = nullptr;
};

} // namespace tw
