#pragma once

#include "tools/deploy/deploy_engine.h"

#include <QSet>
#include <QVector>
#include <QWidget>

namespace tw {

// 高密度可视化部署流程图控件：
// 支持紧凑/详细双视图、大流程分组自动多行换行（适配几十上百个步骤）、点击大流程标题折叠/展开、
// 悬停完整详情提示与单步/回退状态高亮。
class DeployFlowWidget : public QWidget
{
    Q_OBJECT

public:
    explicit DeployFlowWidget(QWidget *parent = nullptr);

    void setPlanAndRecords(const dep::DeployPlan &plan,
                           const QVector<dep::StepExecutionRecord> &records);
    void setSelectedStep(int flatIndex);
    int selectedStep() const { return m_selectedIndex; }

    void setCompactMode(bool compact);
    bool isCompactMode() const { return m_compact; }
    void collapseAllGroups();
    void expandAllGroups();
    int collapsedGroupCount() const { return m_collapsedGroups.size(); }

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    void stepClicked(int flatIndex);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    bool event(QEvent *event) override;

private:
    struct GroupLayout
    {
        QString key;
        QString title;
        int startIdx = 0;
        int endIdx = 0;
        bool collapsed = false;
        QRect boxRect;
        QRect headerRect;
    };

    void rebuildLayout(int availWidth) const;
    int hitTestStep(const QPoint &pos) const;
    int hitTestGroupHeader(const QPoint &pos) const;
    dep::StepRunState effectiveState(int flatIndex) const;

    QVector<dep::FlattenedStep> m_flatSteps;
    QVector<dep::StepExecutionRecord> m_records;
    QSet<QString> m_collapsedGroups;
    int m_selectedIndex = -1;
    bool m_compact = true;

    mutable int m_layoutWidth = -1;
    mutable int m_totalHeight = 120;
    mutable QVector<GroupLayout> m_groups;
    mutable QVector<QRect> m_nodeRects;
};

} // namespace tw
