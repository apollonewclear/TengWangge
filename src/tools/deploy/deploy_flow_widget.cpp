#include "tools/deploy/deploy_flow_widget.h"

#include "shell/theme.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

namespace tw {
namespace {

constexpr int kMarginX = 18;
constexpr int kTopGroupHeaderH = 26;
constexpr int kMarginY = 10;
constexpr int kNodeY = kMarginY + kTopGroupHeaderH + 4;
constexpr int kNodeW = 204;
constexpr int kNodeH = 92;
constexpr int kGapX = 36;

QColor stateAccentColor(dep::StepRunState st, const Theme &theme)
{
    switch (st) {
    case dep::StepRunState::Pending: return theme.border;
    case dep::StepRunState::Running: return theme.primary;
    case dep::StepRunState::Success: return theme.statusSuccess;
    case dep::StepRunState::Failed: return theme.danger;
    case dep::StepRunState::Skipped: return theme.disabledText;
    case dep::StepRunState::Canceled: return theme.accent;
    }
    return theme.border;
}

QColor stateBgColor(dep::StepRunState st, const Theme &theme)
{
    switch (st) {
    case dep::StepRunState::Pending: return theme.panel;
    case dep::StepRunState::Running: return theme.selectionSoft;
    case dep::StepRunState::Success: return QColor(0xee, 0xf9, 0xf2);
    case dep::StepRunState::Failed: return theme.dangerSoft;
    case dep::StepRunState::Skipped: return theme.panelAlt;
    case dep::StepRunState::Canceled: return theme.lockBg;
    }
    return theme.panel;
}

} // namespace

DeployFlowWidget::DeployFlowWidget(QWidget *parent)
    : QWidget(parent)
{
    setMinimumHeight(kNodeY + kNodeH + 16);
    setCursor(Qt::PointingHandCursor);
    setAccessibleName(QStringLiteral("部署执行可视化流程图"));
}

void DeployFlowWidget::setPlanAndRecords(const dep::DeployPlan &plan,
                                         const QVector<dep::StepExecutionRecord> &records)
{
    m_flatSteps = dep::flattenPlanSteps(plan);
    m_records = records;
    if (m_selectedIndex >= m_flatSteps.size())
        m_selectedIndex = m_flatSteps.isEmpty() ? -1 : 0;
    updateGeometry();
    update();
}

void DeployFlowWidget::setSelectedStep(int flatIndex)
{
    if (flatIndex < -1 || flatIndex >= m_flatSteps.size())
        return;
    m_selectedIndex = flatIndex;
    update();
}

QRect DeployFlowWidget::nodeRect(int flatIndex) const
{
    const int x = kMarginX + flatIndex * (kNodeW + kGapX);
    return QRect(x, kNodeY, kNodeW, kNodeH);
}

QSize DeployFlowWidget::sizeHint() const
{
    const int n = qMax(1, m_flatSteps.size());
    const int w = kMarginX * 2 + n * kNodeW + (n - 1) * kGapX;
    return QSize(qMax(480, w), kNodeY + kNodeH + 16);
}

QSize DeployFlowWidget::minimumSizeHint() const
{
    return sizeHint();
}

void DeployFlowWidget::paintEvent(QPaintEvent *)
{
    const Theme &theme = Theme::workbench();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.fillRect(rect(), theme.panelAlt);

    if (m_flatSteps.isEmpty()) {
        p.setPen(theme.textMuted);
        p.drawText(rect(), Qt::AlignCenter,
                   QStringLiteral("当前方案暂无可执行子流程 — 请在“流程配置”页新增大流程/子流程或载入示例方案"));
        return;
    }

    const int n = m_flatSteps.size();

    // 1. 先绘制顶层大流程（Group）分组外框与阶段标题
    int grpStart = 0;
    while (grpStart < n) {
        const QString &topName = m_flatSteps.at(grpStart).topGroupName;
        int grpEnd = grpStart;
        while (grpEnd + 1 < n && m_flatSteps.at(grpEnd + 1).topGroupName == topName)
            ++grpEnd;

        if (!topName.isEmpty()) {
            const QRect firstR = nodeRect(grpStart);
            const QRect lastR = nodeRect(grpEnd);
            const QRect boxR(firstR.left() - 8, kMarginY,
                             (lastR.right() - firstR.left()) + 16,
                             (kNodeY + kNodeH + 8) - kMarginY);

            QPainterPath boxPath;
            boxPath.addRoundedRect(boxR, 7, 7);
            p.fillPath(boxPath, QColor(0xff, 0xff, 0xff, 165));
            p.setBrush(Qt::NoBrush);
            QPen dashPen(theme.chromeSelectedBorder, 1.1, Qt::DashLine);
            p.setPen(dashPen);
            p.drawPath(boxPath);

            QFont fGrp = font();
            fGrp.setPixelSize(11);
            fGrp.setBold(true);
            p.setFont(fGrp);
            p.setPen(theme.primary);
            const QFontMetrics fmGrp(fGrp);
            const QString grpTitle = fmGrp.elidedText(topName, Qt::ElideRight, boxR.width() - 16);
            p.drawText(QRect(boxR.left() + 8, boxR.top() + 4, boxR.width() - 16, 20),
                       Qt::AlignLeft | Qt::AlignVCenter, grpTitle);
        }
        grpStart = grpEnd + 1;
    }

    // 2. 绘制各子步骤卡片与有向箭头连线
    for (int i = 0; i < n; ++i) {
        const dep::FlattenedStep &fs = m_flatSteps.at(i);
        const dep::DeployStep &step = fs.step;
        dep::StepRunState state = fs.effectiveEnabled ? dep::StepRunState::Pending : dep::StepRunState::Skipped;
        const dep::StepExecutionRecord *rec = (i < m_records.size()) ? &m_records.at(i) : nullptr;
        if (rec)
            state = rec->state;

        const QRect r = nodeRect(i);

        // 到下一个节点的有向箭头连线
        if (i + 1 < n) {
            const QRect nextR = nodeRect(i + 1);
            const int y = r.center().y();
            const int x1 = r.right() + 2;
            const int x2 = nextR.left() - 3;
            const QColor arrowCol = (state == dep::StepRunState::Success) ? theme.statusSuccess : theme.border;
            p.setPen(QPen(arrowCol, 2));
            p.drawLine(x1, y, x2 - 5, y);
            QPolygonF head;
            head << QPointF(x2, y)
                 << QPointF(x2 - 7, y - 4)
                 << QPointF(x2 - 7, y + 4);
            p.setBrush(arrowCol);
            p.setPen(Qt::NoPen);
            p.drawPolygon(head);
        }

        // 卡片底色与边框
        const QColor accent = stateAccentColor(state, theme);
        const QColor bg = stateBgColor(state, theme);
        const bool selected = (i == m_selectedIndex);

        QPainterPath cardPath;
        cardPath.addRoundedRect(r, 6, 6);
        p.fillPath(cardPath, bg);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(selected ? theme.primary : accent, selected ? 2.2 : 1.2));
        p.drawPath(cardPath);

        // 左侧状态色条
        QPainterPath barPath;
        barPath.addRoundedRect(QRectF(r.left() + 1, r.top() + 1, 5, r.height() - 2), 2, 2);
        p.fillPath(barPath, accent);

        // 第一行：层级序号 + 类型标签 + 状态徽章
        QFont fSmall = font();
        fSmall.setPixelSize(11);
        fSmall.setBold(true);
        p.setFont(fSmall);
        p.setPen(theme.primary);
        p.drawText(QRect(r.left() + 12, r.top() + 7, 122, 18),
                   Qt::AlignLeft | Qt::AlignVCenter,
                   QStringLiteral("#%1  %2").arg(fs.hierarchyNo, dep::stepTypeName(step.type)));

        const QString stText = dep::stepRunStateName(state);
        const QRect pillR(r.right() - 62, r.top() + 6, 54, 18);
        QPainterPath pillPath;
        pillPath.addRoundedRect(pillR, 3, 3);
        p.fillPath(pillPath, accent);
        p.setPen(state == dep::StepRunState::Pending ? theme.text : theme.panel);
        QFont fPill = font();
        fPill.setPixelSize(10);
        fPill.setBold(true);
        p.setFont(fPill);
        p.drawText(pillR, Qt::AlignCenter, stText);

        // 第二行：流程名称
        QFont fTitle = font();
        fTitle.setPixelSize(12);
        fTitle.setBold(true);
        p.setFont(fTitle);
        p.setPen(fs.effectiveEnabled ? theme.text : theme.disabledText);
        const QFontMetrics fmTitle(fTitle);
        const QString elidedName = fmTitle.elidedText(step.name, Qt::ElideRight, r.width() - 22);
        p.drawText(QRect(r.left() + 12, r.top() + 30, r.width() - 22, 20),
                   Qt::AlignLeft | Qt::AlignVCenter, elidedName);

        // 第三行：起止时间与耗时/文件数
        QFont fMeta = font();
        fMeta.setFamily(QStringLiteral("DejaVu Sans Mono"));
        fMeta.setPixelSize(10);
        p.setFont(fMeta);
        p.setPen(theme.textMuted);

        QString timeLine = QStringLiteral("等待执行");
        QString statLine;
        if (rec && rec->startTime.isValid()) {
            const QString sStr = rec->startTime.toString(QStringLiteral("HH:mm:ss"));
            const QString eStr = rec->endTime.isValid()
                ? rec->endTime.toString(QStringLiteral("HH:mm:ss"))
                : QStringLiteral("...");
            timeLine = QStringLiteral("%1 → %2").arg(sStr, eStr);
            if (rec->state == dep::StepRunState::Success)
                statLine = QStringLiteral("%1ms · %2文件").arg(rec->elapsedMs).arg(rec->filesProcessed);
            else if (rec->state == dep::StepRunState::Failed)
                statLine = QStringLiteral("%1ms · 失败").arg(rec->elapsedMs);
            else if (rec->state == dep::StepRunState::Running)
                statLine = QStringLiteral("正在执行...");
        } else if (!fs.effectiveEnabled) {
            timeLine = QStringLiteral("已禁用");
        }
        p.drawText(QRect(r.left() + 12, r.top() + 54, r.width() - 22, 15),
                   Qt::AlignLeft | Qt::AlignVCenter, timeLine);
        if (!statLine.isEmpty()) {
            p.drawText(QRect(r.left() + 12, r.top() + 70, r.width() - 22, 15),
                       Qt::AlignLeft | Qt::AlignVCenter, statLine);
        }
    }
}

void DeployFlowWidget::mousePressEvent(QMouseEvent *event)
{
    for (int i = 0; i < m_flatSteps.size(); ++i) {
        if (nodeRect(i).contains(event->pos())) {
            m_selectedIndex = i;
            update();
            emit stepClicked(i);
            return;
        }
    }
    QWidget::mousePressEvent(event);
}

} // namespace tw
