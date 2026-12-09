#include "shell/tool_rail.h"

#include "shell/icon_factory.h"
#include "shell/theme.h"

#include <QAction>
#include <QContextMenuEvent>
#include <QFont>
#include <QFontInfo>
#include <QFontMetrics>
#include <QKeyEvent>
#include <QMenu>
#include <QPainter>
#include <QStyledItemDelegate>

namespace tw {
namespace {

constexpr int kRowHeightExpanded = 36;
constexpr int kRowHeightCollapsed = 44;
constexpr int kIconSizeExpanded = 20;
constexpr int kIconSizeCollapsed = 22;

class ToolRailDelegate final : public QStyledItemDelegate
{
public:
    explicit ToolRailDelegate(ToolRail *rail)
        : QStyledItemDelegate(rail)
        , m_rail(rail)
    {
    }

    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override
    {
        const bool collapsed = m_rail && m_rail->isCollapsed();
        return collapsed ? QSize(ToolRail::kCollapsedWidth, kRowHeightCollapsed)
                         : QSize(ToolRail::kExpandedWidth, kRowHeightExpanded);
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override
    {
        const Theme &theme = Theme::workbench();
        const bool collapsed = m_rail && m_rail->isCollapsed();
        const bool enabled = option.state & QStyle::State_Enabled;
        const bool selected = option.state & QStyle::State_Selected;
        const bool available = index.data(ToolRail::AvailableRole).toBool();
        const bool pinned = index.data(ToolRail::PinnedRole).toBool();
        const bool busy = index.data(ToolRail::BusyRole).toBool();
        const bool hovered = (option.state & QStyle::State_MouseOver) && enabled && available;
        const bool focused = (option.state & QStyle::State_HasFocus) && enabled;
        const QRect rect = option.rect;
        const QRect box = rect.adjusted(6, 2, -6, -2);

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);

        if (selected && enabled && available) {
            QLinearGradient selGrad(box.topLeft(), box.topRight());
            QColor leftGlow = theme.primary;
            leftGlow.setAlpha(44);
            QColor rightGlow = theme.accent;
            rightGlow.setAlpha(20);
            selGrad.setColorAt(0.0, leftGlow);
            selGrad.setColorAt(1.0, rightGlow);
            QColor rim = focused ? theme.primary : theme.chromeSelectedBorder;
            rim.setAlpha(focused ? 230 : 140);
            painter->setPen(QPen(rim, 1));
            painter->setBrush(selGrad);
            painter->drawRoundedRect(box, 7, 7);

            // 左侧 3px 极光渐变霓虹指示条 + 柔光晕染
            QColor barHalo = theme.primary;
            barHalo.setAlpha(70);
            painter->setPen(Qt::NoPen);
            painter->setBrush(barHalo);
            painter->drawRoundedRect(QRectF(box.left(), box.top() + 4, 5.5, box.height() - 8), 2.5, 2.5);

            QLinearGradient barGrad(box.left(), box.top() + 5, box.left(), box.bottom() - 5);
            barGrad.setColorAt(0.0, theme.primary);
            barGrad.setColorAt(1.0, theme.accent);
            painter->setBrush(barGrad);
            painter->drawRoundedRect(QRectF(box.left() + 1, box.top() + 5, 3.2, box.height() - 10), 1.6, 1.6);
        } else if (selected) {
            painter->setPen(QPen(theme.border, 1));
            painter->setBrush(theme.borderSoft);
            painter->drawRoundedRect(box, 6, 6);
        } else if (hovered) {
            painter->setPen(Qt::NoPen);
            painter->setBrush(theme.chromeHover);
            painter->drawRoundedRect(box, 6, 6);
        } else if (focused) {
            painter->setPen(QPen(theme.primary, 1));
            painter->setBrush(Qt::NoBrush);
            painter->drawRoundedRect(box, 6, 6);
        }

        const QString iconKey = index.data(ToolRail::IconKeyRole).toString();
        const int iconSize = collapsed ? kIconSizeCollapsed : kIconSizeExpanded;
        const qreal dpr = painter->device() ? painter->device()->devicePixelRatioF() : 2.0;
        const QPixmap icon = (!enabled || !available)
            ? IconFactory::pixmap(iconKey, iconSize, theme.disabledText, dpr, theme.disabledText)
            : IconFactory::pixmap(iconKey, iconSize, theme.primary, dpr, theme.accent);

        if (collapsed) {
            const int iconX = rect.left() + (rect.width() - iconSize) / 2;
            const int iconY = rect.top() + (rect.height() - iconSize) / 2;
            painter->drawPixmap(iconX, iconY, icon);
            if (!available) {
                painter->setPen(Qt::NoPen);
                painter->setBrush(theme.danger);
                painter->drawEllipse(QPointF(rect.right() - 10, rect.top() + 10), 3.0, 3.0);
            } else if (busy) {
                QColor halo = theme.logWarning;
                halo.setAlpha(70);
                painter->setPen(Qt::NoPen);
                painter->setBrush(halo);
                painter->drawEllipse(QPointF(rect.right() - 10, rect.top() + 10), 5.5, 5.5);
                painter->setBrush(theme.logWarning);
                painter->drawEllipse(QPointF(rect.right() - 10, rect.top() + 10), 3.0, 3.0);
            }
            painter->restore();
            return;
        }

        const int iconX = box.left() + 10;
        const int iconY = rect.top() + (rect.height() - iconSize) / 2;
        painter->drawPixmap(iconX, iconY, icon);

        if (!available) {
            painter->setPen(Qt::NoPen);
            painter->setBrush(theme.danger);
            painter->drawEllipse(QPointF(iconX + iconSize - 2, iconY + 2), 3.0, 3.0);
        }

        const int basePx = option.font.pixelSize() > 0 ? option.font.pixelSize()
                                                       : QFontInfo(option.font).pixelSize();
        QFont font = option.font;
        font.setPixelSize(qBound(12, basePx, 13));
        font.setBold(selected && available);
        painter->setFont(font);

        QColor textColor = theme.chromeText;
        if (!enabled)
            textColor = selected ? theme.textMuted : theme.disabledText;
        else if (!available)
            textColor = theme.disabledText;
        painter->setPen(textColor);

        const int rightReserve = (pinned || busy) ? 24 : 10;
        const QFontMetrics metrics(font);
        const QRect textRect(iconX + iconSize + 9, rect.top(),
                             box.right() - (iconX + iconSize + 9) - rightReserve, rect.height());
        painter->drawText(textRect, Qt::AlignLeft | Qt::AlignVCenter,
                          metrics.elidedText(index.data(Qt::DisplayRole).toString(),
                                             Qt::ElideRight, textRect.width()));

        if (busy && available) {
            const QPointF dotCenter(box.right() - 12, rect.center().y());
            QColor halo = theme.logWarning;
            halo.setAlpha(68);
            painter->setPen(Qt::NoPen);
            painter->setBrush(halo);
            painter->drawEllipse(dotCenter, 6.0, 6.0);
            painter->setBrush(theme.logWarning);
            painter->drawEllipse(dotCenter, 3.2, 3.2);
        } else if (pinned && available) {
            QFont starFont = font;
            starFont.setPixelSize(11);
            starFont.setBold(false);
            painter->setFont(starFont);
            painter->setPen(selected ? theme.accent : theme.chromeDisabled);
            const QRect starRect(box.right() - 20, rect.top(), 16, rect.height());
            painter->drawText(starRect, Qt::AlignCenter, QStringLiteral("★"));
        }

        painter->restore();
    }

private:
    ToolRail *m_rail = nullptr;
};

} // namespace

ToolRail::ToolRail(QWidget *parent)
    : QListWidget(parent)
{
    setObjectName(QStringLiteral("toolRail"));
    setAccessibleName(QStringLiteral("工具模块栏"));
    setItemDelegate(new ToolRailDelegate(this));
    setFlow(QListView::TopToBottom);
    setWrapping(false);
    setSelectionMode(QAbstractItemView::SingleSelection);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setFrameShape(QFrame::NoFrame);
    setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    setUniformItemSizes(true);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    setFixedWidth(kExpandedWidth);
    setToolTip(QString());
}

void ToolRail::setTools(const QVector<ToolInfo> &tools)
{
    clear();
    const bool useDefaults = m_pinnedIds.isEmpty();
    for (int i = 0; i < tools.size(); ++i) {
        const ToolInfo &info = tools.at(i);
        if (useDefaults && info.defaultPinned)
            m_pinnedIds.insert(info.id);
        auto *item = new QListWidgetItem(info.title);
        const QString shortcutHint = i < 9
            ? QStringLiteral(" (Ctrl+%1)").arg(i + 1)
            : QString();
        const QString tip = QStringLiteral("[%1] %2%3")
                                .arg(info.effectiveCategory(),
                                     info.summary.isEmpty() ? info.title : info.summary,
                                     shortcutHint);
        item->setData(IconKeyRole, info.iconKey);
        item->setData(AvailableRole, true);
        item->setData(SummaryRole, tip);
        item->setData(ToolIdRole, info.id);
        item->setData(CategoryRole, info.effectiveCategory());
        item->setData(PinnedRole, m_pinnedIds.contains(info.id));
        if (i < 9)
            item->setData(ShortcutRole, QString::number(i + 1));
        item->setToolTip(tip);
        item->setData(Qt::AccessibleTextRole, info.title);
        addItem(item);
    }
    updateItemSizes();
    applyFilter();
    updateGeometry();
}

void ToolRail::setAvailable(int index, bool available, const QString &reason)
{
    QListWidgetItem *entry = item(index);
    if (!entry)
        return;
    entry->setData(AvailableRole, available);
    if (!available)
        entry->setToolTip(reason.isEmpty() ? QStringLiteral("工具不可用") : reason);
    else
        entry->setToolTip(entry->data(SummaryRole).toString());
    viewport()->update();
}

bool ToolRail::isAvailable(int index) const
{
    const QListWidgetItem *entry = item(index);
    return entry && entry->data(AvailableRole).toBool();
}

void ToolRail::setToolBusy(int index, bool busy, const QString &reason)
{
    QListWidgetItem *entry = item(index);
    if (!entry)
        return;
    entry->setData(BusyRole, busy);
    entry->setData(BusyReasonRole, busy ? reason : QString());
    if (entry->data(AvailableRole).toBool()) {
        const QString baseTip = entry->data(SummaryRole).toString();
        if (busy) {
            entry->setToolTip(QStringLiteral("%1\n● 运行中：%2")
                                  .arg(baseTip, reason.isEmpty() ? QStringLiteral("后台任务执行中") : reason));
        } else {
            entry->setToolTip(baseTip);
        }
    }
    viewport()->update();
}

bool ToolRail::isToolBusy(int index) const
{
    const QListWidgetItem *entry = item(index);
    return entry && entry->data(BusyRole).toBool();
}

void ToolRail::setCollapsed(bool collapsed)
{
    if (m_collapsed == collapsed)
        return;
    m_collapsed = collapsed;
    setFixedWidth(m_collapsed ? kCollapsedWidth : kExpandedWidth);
    updateItemSizes();
    doItemsLayout();
    viewport()->update();
    updateGeometry();
}

void ToolRail::setFilterMode(FilterMode mode)
{
    if (m_filterMode == mode)
        return;
    m_filterMode = mode;
    applyFilter();
}

void ToolRail::setPinnedToolIds(const QStringList &ids)
{
    m_pinnedIds = QSet<QString>(ids.begin(), ids.end());
    for (int i = 0; i < count(); ++i) {
        QListWidgetItem *it = item(i);
        it->setData(PinnedRole, m_pinnedIds.contains(it->data(ToolIdRole).toString()));
    }
    applyFilter();
    viewport()->update();
}

QStringList ToolRail::pinnedToolIds() const
{
    QStringList ordered;
    for (int i = 0; i < count(); ++i) {
        const QString id = item(i)->data(ToolIdRole).toString();
        if (m_pinnedIds.contains(id))
            ordered.append(id);
    }
    return ordered;
}

bool ToolRail::isToolPinned(const QString &toolId) const
{
    return m_pinnedIds.contains(toolId);
}

void ToolRail::togglePin(const QString &toolId)
{
    if (toolId.isEmpty())
        return;
    const bool nowPinned = !m_pinnedIds.contains(toolId);
    if (nowPinned)
        m_pinnedIds.insert(toolId);
    else
        m_pinnedIds.remove(toolId);

    for (int i = 0; i < count(); ++i) {
        QListWidgetItem *it = item(i);
        if (it->data(ToolIdRole).toString() == toolId)
            it->setData(PinnedRole, nowPinned);
    }
    applyFilter();
    viewport()->update();
    emit pinToggled(toolId, nowPinned);
}

void ToolRail::setRecentToolIds(const QStringList &ids)
{
    m_recentIds = ids;
    if (m_filterMode == FilterMode::Recent)
        applyFilter();
}

void ToolRail::applyFilter()
{
    for (int i = 0; i < count(); ++i) {
        const QString id = item(i)->data(ToolIdRole).toString();
        bool visible = true;
        if (m_filterMode == FilterMode::Pinned)
            visible = m_pinnedIds.contains(id);
        else if (m_filterMode == FilterMode::Recent)
            visible = m_recentIds.contains(id);
        setRowHidden(i, !visible);
    }
}

void ToolRail::updateItemSizes()
{
    const QSize sz = m_collapsed ? QSize(kCollapsedWidth, kRowHeightCollapsed)
                                 : QSize(kExpandedWidth, kRowHeightExpanded);
    for (int i = 0; i < count(); ++i)
        item(i)->setSizeHint(sz);
}

QSize ToolRail::sizeHint() const
{
    return QSize(m_collapsed ? kCollapsedWidth : kExpandedWidth, 420);
}

QSize ToolRail::minimumSizeHint() const
{
    return QSize(m_collapsed ? kCollapsedWidth : kExpandedWidth, 160);
}

void ToolRail::keyPressEvent(QKeyEvent *event)
{
    if (event->modifiers() == Qt::NoModifier) {
        if (event->key() == Qt::Key_Up || event->key() == Qt::Key_Left) {
            for (int r = currentRow() - 1; r >= 0; --r) {
                if (!isRowHidden(r)) {
                    setCurrentRow(r);
                    break;
                }
            }
            event->accept();
            return;
        }
        if (event->key() == Qt::Key_Down || event->key() == Qt::Key_Right) {
            for (int r = currentRow() + 1; r < count(); ++r) {
                if (!isRowHidden(r)) {
                    setCurrentRow(r);
                    break;
                }
            }
            event->accept();
            return;
        }
    }
    QListWidget::keyPressEvent(event);
}

void ToolRail::contextMenuEvent(QContextMenuEvent *event)
{
    QListWidgetItem *it = itemAt(event->pos());
    if (!it)
        return;
    const int rowIdx = row(it);
    const QString toolId = it->data(ToolIdRole).toString();
    const bool pinned = m_pinnedIds.contains(toolId);

    QMenu menu(this);
    QAction *splitAct = menu.addAction(QStringLiteral("◫ 在右侧分屏打开"));
    menu.addSeparator();
    QAction *pinAct = menu.addAction(pinned ? QStringLiteral("取消置顶（移出常用）")
                                            : QStringLiteral("★ 置顶到常用"));
    QAction *chosen = menu.exec(event->globalPos());
    if (chosen == splitAct)
        emit openInSplitRequested(rowIdx);
    else if (chosen == pinAct)
        togglePin(toolId);
}

} // namespace tw
