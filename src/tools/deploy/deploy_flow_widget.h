#pragma once

#include "tools/deploy/deploy_engine.h"

#include <QVector>
#include <QWidget>

namespace tw {

// 可视化部署流程图控件（SCADA 工业风格节点卡片 + 有向连线 + 实时状态与起止时间展示）。
class DeployFlowWidget : public QWidget
{
    Q_OBJECT

public:
    explicit DeployFlowWidget(QWidget *parent = nullptr);

    void setPlanAndRecords(const dep::DeployPlan &plan,
                           const QVector<dep::StepExecutionRecord> &records);
    void setSelectedStep(int index);
    int selectedStep() const { return m_selectedIndex; }

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    void stepClicked(int index);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;

private:
    QRect nodeRect(int index) const;

    dep::DeployPlan m_plan;
    QVector<dep::StepExecutionRecord> m_records;
    int m_selectedIndex = -1;
};

} // namespace tw
