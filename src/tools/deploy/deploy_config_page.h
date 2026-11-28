#pragma once

#include "core/platform_services.h"
#include "tools/deploy/deploy_engine.h"

#include <QVector>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;

namespace tw {

// 部署流程可视化配置页：
// 左侧多方案管理（新建/删除/示例/导入导出）+ 右侧步骤编排表（新增/上移/下移/删除）+
// 底部步骤属性编辑卡片（按 解压缩 / 目录拷贝 / 文件拷贝 动态切换表单并实时预览落盘路径）。
class DeployConfigPage : public QWidget
{
    Q_OBJECT

public:
    explicit DeployConfigPage(const ToolServices &services, QWidget *parent = nullptr);

    void reloadPlans();
    bool loadSamplePlan();
    const QVector<dep::DeployPlan> &plans() const { return m_plans; }
    int currentPlanIndex() const { return m_currentPlanIdx; }

signals:
    void plansChanged(const QVector<dep::DeployPlan> &plans, int currentPlanIdx);

private:
    void rebuildPlanTable();
    void selectPlan(int planIndex);
    void rebuildStepTable();
    void loadStepIntoEditor(int stepIndex);
    void updateEditorVisibility();
    void updatePreviewLabel();

    void addPlan();
    void deletePlan();
    void importPlan();
    void exportPlan();
    void savePlanMeta();

    void addStep();
    void saveCurrentStep();
    void moveStep(int delta);
    void deleteStep();
    void browseSource();
    void browseTarget();
    void persistAndNotify(const QString &statusMsg);

    ToolServices m_services;
    QVector<dep::DeployPlan> m_plans;
    int m_currentPlanIdx = -1;
    int m_currentStepIdx = -1;
    bool m_loadingUi = false;

    QTableWidget *m_planTable = nullptr;
    QLineEdit *m_planNameEdit = nullptr;
    QCheckBox *m_stopOnErrorCheck = nullptr;
    QCheckBox *m_autoBackupCheck = nullptr;
    QTableWidget *m_stepTable = nullptr;

    QComboBox *m_stepTypeCombo = nullptr;
    QLineEdit *m_stepNameEdit = nullptr;
    QCheckBox *m_stepEnabledCheck = nullptr;
    QCheckBox *m_stepOverwriteCheck = nullptr;
    QLabel *m_srcLabel = nullptr;
    QLineEdit *m_srcEdit = nullptr;
    QPushButton *m_insertVarBtn = nullptr;
    QLabel *m_dstLabel = nullptr;
    QLineEdit *m_dstEdit = nullptr;
    QLabel *m_dirModeLabel = nullptr;
    QComboBox *m_dirModeCombo = nullptr;
    QLineEdit *m_noteEdit = nullptr;
    QLabel *m_previewLabel = nullptr;
};

} // namespace tw
