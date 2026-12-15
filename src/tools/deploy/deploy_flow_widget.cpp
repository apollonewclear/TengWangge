#include "tools/deploy/deploy_flow_widget.h"

#include "shell/theme.h"

#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QResizeEvent>
#include <QToolTip>

namespace tw {
namespace {

constexpr int kOuterMarginX = 12;
constexpr int kOuterMarginY = 8;
constexpr int kGroupGapY = 8;
constexpr int kGroupHeaderH = 26;
constexpr int kGroupPadX = 10;
constexpr int kGroupPadBottom = 8;

QColor stateAccentColor(dep::StepRunState st, const Theme &theme)
{
    switch (st) {
    case dep::StepRunState::Pending: return theme.border;
    case dep::StepRunState::Running: return theme.primary;
    case dep::StepRunState::Success: return theme.statusSuccess;
    case dep::StepRunState::Failed: return theme.danger;
    case dep::StepRunState::Skipped: return theme.disabledText;
    case dep::StepRunState::Canceled: return theme.accent;
    case dep::StepRunState::RolledBack:
        return Theme::activeMode() == ThemeMode::Dark ? QColor(0xa7, 0x8b, 0xfa) : QColor(0x7c, 0x3a, 0xed);
    }
    return theme.border;
}

QColor stateBgColor(dep::StepRunState st, const Theme &theme)
{
    const bool dark = (Theme::activeMode() == ThemeMode::Dark);
    switch (st) {
    case dep::StepRunState::Pending: return theme.panel;
    case dep::StepRunState::Running: return theme.selectionSoft;
    case dep::StepRunState::Success: return theme.successSoft;
    case dep::StepRunState::Failed: return theme.dangerSoft;
    case dep::StepRunState::Skipped: return theme.panelAlt;
    case dep::StepRunState::Canceled: return theme.lockBg;
    case dep::StepRunState::RolledBack: return dark ? QColor(0x2b, 0x1d, 0x42) : QColor(0xf4, 0xef, 0xff);
    }
    return theme.panel;
}

} // namespace

DeployFlowWidget::DeployFlowWidget(QWidget *parent)
    : QWidget(parent)
{
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    setCursor(Qt::PointingHandCursor);
    setMouseTracking(true);
    setAccessibleName(QStringLiteral("部署执行可视化流程图"));
}

void DeployFlowWidget::setPlanAndRecords(const dep::DeployPlan &plan,
                                         const QVector<dep::StepExecutionRecord> &records)
{
    m_flatSteps = dep::flattenPlanSteps(plan);
    m_records = records;
    if (m_selectedIndex >= m_flatSteps.size())
        m_selectedIndex = m_flatSteps.isEmpty() ? -1 : 0;
    m_layoutWidth = -1;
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

void DeployFlowWidget::setCompactMode(bool compact)
{
    if (m_compact == compact)
        return;
    m_compact = compact;
    m_layoutWidth = -1;
    updateGeometry();
    update();
}

void DeployFlowWidget::collapseAllGroups()
{
    m_collapsedGroups.clear();
    rebuildLayout(qMax(480, width()));
    for (const GroupLayout &g : m_groups)
        m_collapsedGroups.insert(g.key);
    m_layoutWidth = -1;
    updateGeometry();
    update();
}

void DeployFlowWidget::expandAllGroups()
{
    m_collapsedGroups.clear();
    m_layoutWidth = -1;
    updateGeometry();
    update();
}

dep::StepRunState DeployFlowWidget::effectiveState(int flatIndex) const
{
    if (flatIndex < 0 || flatIndex >= m_flatSteps.size())
        return dep::StepRunState::Pending;
    if (flatIndex < m_records.size())
        return m_records.at(flatIndex).state;
    return m_flatSteps.at(flatIndex).effectiveEnabled ? dep::StepRunState::Pending : dep::StepRunState::Skipped;
}

void DeployFlowWidget::rebuildLayout(int availWidth) const
{
    const int w = qMax(360, availWidth);
    if (m_layoutWidth == w && m_nodeRects.size() == m_flatSteps.size())
        return;
    m_layoutWidth = w;
    m_groups.clear();
    m_nodeRects.fill(QRect(), m_flatSteps.size());

    const int n = m_flatSteps.size();
    if (n == 0) {
        m_totalHeight = 96;
        return;
    }

    const int cardW = m_compact ? 142 : 186;
    const int cardH = m_compact ? 48 : 76;
    const int gapX = m_compact ? 16 : 22;
    const int gapY = m_compact ? 8 : 10;

    const int boxW = w - kOuterMarginX * 2;
    const int innerW = qMax(cardW, boxW - kGroupPadX * 2);
    const int colsPerRow = qMax(1, (innerW + gapX) / (cardW + gapX));

    int curY = kOuterMarginY;
    int idx = 0;
    int grpSeq = 0;
    while (idx < n) {
        const QString topName = m_flatSteps.at(idx).topGroupName;
        int endIdx = idx;
        while (endIdx + 1 < n && m_flatSteps.at(endIdx + 1).topGroupName == topName)
            ++endIdx;

        GroupLayout gl;
        gl.key = QStringLiteral("%1:%2").arg(grpSeq++).arg(topName.isEmpty() ? QStringLiteral("default") : topName);
        gl.title = topName.isEmpty() ? QStringLiteral("部署流程步骤") : topName;
        gl.startIdx = idx;
        gl.endIdx = endIdx;
        gl.collapsed = m_collapsedGroups.contains(gl.key);

        const int count = endIdx - idx + 1;
        gl.headerRect = QRect(kOuterMarginX, curY, boxW, kGroupHeaderH);
        if (gl.collapsed) {
            gl.boxRect = QRect(kOuterMarginX, curY, boxW, kGroupHeaderH + 4);
            curY = gl.boxRect.bottom() + kGroupGapY;
        } else {
            const int rows = (count + colsPerRow - 1) / colsPerRow;
            const int contentY = curY + kGroupHeaderH + 4;
            for (int k = 0; k < count; ++k) {
                const int r = k / colsPerRow;
                const int c = k % colsPerRow;
                const int x = kOuterMarginX + kGroupPadX + c * (cardW + gapX);
                const int y = contentY + r * (cardH + gapY);
                m_nodeRects[idx + k] = QRect(x, y, cardW, cardH);
            }
            const int contentH = rows * cardH + (rows - 1) * gapY;
            gl.boxRect = QRect(kOuterMarginX, curY, boxW, kGroupHeaderH + 4 + contentH + kGroupPadBottom);
            curY = gl.boxRect.bottom() + kGroupGapY;
        }
        m_groups.append(gl);
        idx = endIdx + 1;
    }

    m_totalHeight = qMax(96, curY + 4);
}

QSize DeployFlowWidget::sizeHint() const
{
    const int w = width() > 100 ? width() : 960;
    rebuildLayout(w);
    return QSize(w, m_totalHeight);
}

QSize DeployFlowWidget::minimumSizeHint() const
{
    const int w = width() > 100 ? width() : 420;
    rebuildLayout(w);
    return QSize(360, m_totalHeight);
}

void DeployFlowWidget::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    m_layoutWidth = -1;
    updateGeometry();
}

int DeployFlowWidget::hitTestStep(const QPoint &pos) const
{
    rebuildLayout(width());
    for (int i = 0; i < m_nodeRects.size(); ++i) {
        if (!m_nodeRects.at(i).isNull() && m_nodeRects.at(i).contains(pos))
            return i;
    }
    return -1;
}

int DeployFlowWidget::hitTestGroupHeader(const QPoint &pos) const
{
    rebuildLayout(width());
    for (int i = 0; i < m_groups.size(); ++i) {
        if (m_groups.at(i).headerRect.contains(pos))
            return i;
    }
    return -1;
}

bool DeployFlowWidget::event(QEvent *event)
{
    if (event->type() == QEvent::ToolTip) {
        auto *he = static_cast<QHelpEvent *>(event);
        const int idx = hitTestStep(he->pos());
        if (idx >= 0 && idx < m_flatSteps.size()) {
            const dep::FlattenedStep &fs = m_flatSteps.at(idx);
            const dep::StepExecutionRecord *rec = (idx < m_records.size()) ? &m_records.at(idx) : nullptr;
            const dep::StepRunState st = effectiveState(idx);
            QStringList lines;
            lines << QStringLiteral("#%1  %2").arg(fs.hierarchyNo, fs.step.name);
            lines << QStringLiteral("类型：%1  |  遇错策略：%2  |  状态：%3")
                         .arg(dep::stepTypeName(fs.step.type),
                              dep::errorPolicyName(fs.step.errorPolicy),
                              dep::stepRunStateName(st));
            if (!fs.groupPath.isEmpty())
                lines << QStringLiteral("所属大流程：%1").arg(fs.groupPath);
            lines << QStringLiteral("源：%1").arg(fs.step.sourcePath);
            lines << QStringLiteral("目标：%1").arg(fs.step.targetPath);
            if (rec && rec->startTime.isValid()) {
                lines << QStringLiteral("时间：%1 → %2（%3 ms，%4 文件）")
                             .arg(rec->startTime.toString(QStringLiteral("HH:mm:ss")),
                                  rec->endTime.isValid() ? rec->endTime.toString(QStringLiteral("HH:mm:ss")) : QStringLiteral("..."))
                             .arg(rec->elapsedMs)
                             .arg(rec->filesProcessed);
            }
            if (rec && !rec->summary.isEmpty())
                lines << QStringLiteral("摘要：%1").arg(rec->summary);
            QToolTip::showText(he->globalPos(), lines.join(QLatin1Char('\n')), this);
            return true;
        }
        QToolTip::hideText();
    }
    return QWidget::event(event);
}

void DeployFlowWidget::paintEvent(QPaintEvent *)
{
    const Theme &theme = Theme::workbench();
    rebuildLayout(width());

    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.fillRect(rect(), theme.panelAlt);

    if (m_flatSteps.isEmpty()) {
        p.setPen(theme.textMuted);
        p.drawText(rect(), Qt::AlignCenter,
                   QStringLiteral("当前方案暂无可执行子流程 — 请在“流程配置”页新增大流程/子流程或载入示例方案"));
        return;
    }

    // 1. 绘制各大流程分组外框与可折叠标题栏
    for (const GroupLayout &g : m_groups) {
        int okCnt = 0, failCnt = 0, rbCnt = 0, pendCnt = 0;
        for (int i = g.startIdx; i <= g.endIdx; ++i) {
            const auto st = effectiveState(i);
            if (st == dep::StepRunState::Success)
                ++okCnt;
            else if (st == dep::StepRunState::Failed)
                ++failCnt;
            else if (st == dep::StepRunState::RolledBack)
                ++rbCnt;
            else if (st == dep::StepRunState::Pending || st == dep::StepRunState::Running)
                ++pendCnt;
        }

        QPainterPath boxPath;
        boxPath.addRoundedRect(g.boxRect, 6, 6);
        QColor boxFill = theme.panelAlt;
        boxFill.setAlpha(Theme::activeMode() == ThemeMode::Dark ? 210 : 185);
        p.fillPath(boxPath, boxFill);
        p.setBrush(Qt::NoBrush);
        QPen borderPen(failCnt > 0 ? theme.danger : theme.chromeSelectedBorder, 1.0,
                       g.collapsed ? Qt::SolidLine : Qt::DashLine);
        p.setPen(borderPen);
        p.drawPath(boxPath);

        // 标题文字（含折叠指示箭与统计）
        QFont fGrp = font();
        fGrp.setPixelSize(11);
        fGrp.setBold(true);
        p.setFont(fGrp);
        p.setPen(theme.primary);

        const QString arrow = g.collapsed ? QStringLiteral("▶ ") : QStringLiteral("▼ ");
        const int totalInGrp = g.endIdx - g.startIdx + 1;
        QStringList stats;
        stats << QStringLiteral("%1步").arg(totalInGrp);
        if (okCnt > 0)
            stats << QStringLiteral("成功%1").arg(okCnt);
        if (failCnt > 0)
            stats << QStringLiteral("失败%1").arg(failCnt);
        if (rbCnt > 0)
            stats << QStringLiteral("回退%1").arg(rbCnt);
        if (pendCnt > 0)
            stats << QStringLiteral("待执行%1").arg(pendCnt);
        const QString rightStat = stats.join(QStringLiteral(" · "));

        const QFontMetrics fmGrp(fGrp);
        const int statW = fmGrp.horizontalAdvance(rightStat) + 12;
        const int titleAvail = qMax(80, g.headerRect.width() - statW - 20);
        const QString leftTitle = fmGrp.elidedText(arrow + g.title, Qt::ElideRight, titleAvail);
        p.drawText(QRect(g.headerRect.left() + 8, g.headerRect.top() + 3, titleAvail, 20),
                   Qt::AlignLeft | Qt::AlignVCenter, leftTitle);

        QFont fStat = font();
        fStat.setPixelSize(10);
        p.setFont(fStat);
        p.setPen(failCnt > 0 ? theme.danger : theme.textMuted);
        p.drawText(QRect(g.headerRect.right() - statW - 6, g.headerRect.top() + 3, statW, 20),
                   Qt::AlignRight | Qt::AlignVCenter, rightStat);
    }

    // 2. 绘制展开组内的子步骤卡片与同行有向连线
    for (int i = 0; i < m_flatSteps.size(); ++i) {
        const QRect r = m_nodeRects.at(i);
        if (r.isNull())
            continue;

        const dep::FlattenedStep &fs = m_flatSteps.at(i);
        const dep::DeployStep &step = fs.step;
        const dep::StepExecutionRecord *rec = (i < m_records.size()) ? &m_records.at(i) : nullptr;
        const dep::StepRunState state = effectiveState(i);

        // 同行相邻卡片绘制有向箭头
        if (i + 1 < m_flatSteps.size() && !m_nodeRects.at(i + 1).isNull()
            && m_nodeRects.at(i + 1).top() == r.top()) {
            const QRect nextR = m_nodeRects.at(i + 1);
            const int y = r.center().y();
            const int x1 = r.right() + 2;
            const int x2 = nextR.left() - 2;
            if (x2 > x1 + 6) {
                const QColor arrowCol = (state == dep::StepRunState::Success) ? theme.statusSuccess : theme.border;
                p.setPen(QPen(arrowCol, 1.6));
                p.drawLine(x1, y, x2 - 4, y);
                QPolygonF head;
                head << QPointF(x2, y) << QPointF(x2 - 5, y - 3) << QPointF(x2 - 5, y + 3);
                p.setBrush(arrowCol);
                p.setPen(Qt::NoPen);
                p.drawPolygon(head);
            }
        }

        const QColor accent = stateAccentColor(state, theme);
        const QColor bg = stateBgColor(state, theme);
        const bool selected = (i == m_selectedIndex);

        QPainterPath cardPath;
        cardPath.addRoundedRect(r, 5, 5);
        p.fillPath(cardPath, bg);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(selected ? theme.primary : accent, selected ? 2.0 : 1.1));
        p.drawPath(cardPath);

        // 左侧状态色条
        QPainterPath barPath;
        barPath.addRoundedRect(QRectF(r.left() + 1, r.top() + 1, 4, r.height() - 2), 2, 2);
        p.fillPath(barPath, accent);

        // 第一行：层级序号 +（详细模式带类型）+ 状态徽章
        QFont fSmall = font();
        fSmall.setPixelSize(10);
        fSmall.setBold(true);
        p.setFont(fSmall);
        p.setPen(theme.primary);
        const int pillW = m_compact ? 44 : 50;
        const QRect pillR(r.right() - pillW - 5, r.top() + 4, pillW, 16);
        const QString headTxt = m_compact
            ? QStringLiteral("#%1").arg(fs.hierarchyNo)
            : QStringLiteral("#%1 %2").arg(fs.hierarchyNo, dep::stepTypeName(step.type));
        p.drawText(QRect(r.left() + 9, r.top() + 4, pillR.left() - r.left() - 12, 16),
                   Qt::AlignLeft | Qt::AlignVCenter, headTxt);

        QPainterPath pillPath;
        pillPath.addRoundedRect(pillR, 3, 3);
        p.fillPath(pillPath, accent);
        p.setPen(state == dep::StepRunState::Pending ? theme.text : theme.panel);
        QFont fPill = font();
        fPill.setPixelSize(9);
        fPill.setBold(true);
        p.setFont(fPill);
        p.drawText(pillR, Qt::AlignCenter, dep::stepRunStateName(state));

        // 第二行：流程名称
        QFont fTitle = font();
        fTitle.setPixelSize(m_compact ? 11 : 12);
        fTitle.setBold(true);
        p.setFont(fTitle);
        p.setPen(fs.effectiveEnabled ? theme.text : theme.disabledText);
        const QFontMetrics fmTitle(fTitle);
        const QString elidedName = fmTitle.elidedText(step.name, Qt::ElideRight, r.width() - 16);
        p.drawText(QRect(r.left() + 9, r.top() + (m_compact ? 23 : 25), r.width() - 16, 18),
                   Qt::AlignLeft | Qt::AlignVCenter, elidedName);

        // 详细模式第三行：起止时间与耗时/文件数
        if (!m_compact) {
            QFont fMeta = font();
            fMeta.setFamily(QStringLiteral("DejaVu Sans Mono"));
            fMeta.setPixelSize(10);
            p.setFont(fMeta);
            p.setPen(theme.textMuted);

            QString metaLine = fs.effectiveEnabled ? QStringLiteral("等待执行") : QStringLiteral("已禁用");
            if (rec && rec->state == dep::StepRunState::RolledBack) {
                metaLine = QStringLiteral("已回退");
            } else if (rec && rec->startTime.isValid()) {
                const QString sStr = rec->startTime.toString(QStringLiteral("HH:mm:ss"));
                metaLine = QStringLiteral("%1 · %2ms · %3文件").arg(sStr).arg(rec->elapsedMs).arg(rec->filesProcessed);
            }
            p.drawText(QRect(r.left() + 9, r.top() + 49, r.width() - 16, 16),
                       Qt::AlignLeft | Qt::AlignVCenter,
                       QFontMetrics(fMeta).elidedText(metaLine, Qt::ElideRight, r.width() - 16));
        }
    }
}

void DeployFlowWidget::mousePressEvent(QMouseEvent *event)
{
    const int grpIdx = hitTestGroupHeader(event->pos());
    if (grpIdx >= 0 && grpIdx < m_groups.size()) {
        const QString key = m_groups.at(grpIdx).key;
        if (m_collapsedGroups.contains(key))
            m_collapsedGroups.remove(key);
        else
            m_collapsedGroups.insert(key);
        m_layoutWidth = -1;
        updateGeometry();
        update();
        return;
    }

    const int stepIdx = hitTestStep(event->pos());
    if (stepIdx >= 0) {
        m_selectedIndex = stepIdx;
        update();
        emit stepClicked(stepIdx);
        return;
    }
    QWidget::mousePressEvent(event);
}

} // namespace tw
