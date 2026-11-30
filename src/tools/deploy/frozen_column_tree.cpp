#include "tools/deploy/frozen_column_tree.h"

#include <QHeaderView>
#include <QResizeEvent>
#include <QScrollBar>
#include <QTreeView>

namespace tw {

FrozenColumnTreeWidget::FrozenColumnTreeWidget(int frozenColumnCount, QWidget *parent)
    : QTreeWidget(parent)
    , m_frozenCols(qMax(0, frozenColumnCount))
    , m_frozenView(new QTreeView(this))
{
    setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    header()->setStretchLastSection(false);

    m_frozenView->setModel(model());
    m_frozenView->setSelectionModel(selectionModel());
    m_frozenView->setFocusPolicy(Qt::NoFocus);
    m_frozenView->setFrameShape(QFrame::NoFrame);
    m_frozenView->setAlternatingRowColors(true);
    m_frozenView->setUniformRowHeights(true);
    m_frozenView->setIndentation(18);
    m_frozenView->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_frozenView->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_frozenView->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_frozenView->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_frozenView->header()->setStretchLastSection(false);
    m_frozenView->setStyleSheet(QStringLiteral(
        "QTreeView { border: none; border-right: 1px solid #c2ccd8; }"));

    viewport()->stackUnder(m_frozenView);
    m_frozenView->show();

    // 1. 双向同步列宽拖拽（在冻结表头或主表头均可拖拽调整宽度）
    connect(header(), &QHeaderView::sectionResized, this, [this](int logicalIdx, int, int newSize) {
        if (m_syncing)
            return;
        if (logicalIdx < m_frozenCols) {
            m_syncing = true;
            m_frozenView->setColumnWidth(logicalIdx, newSize);
            m_syncing = false;
            updateFrozenGeometry();
        }
    });
    connect(m_frozenView->header(), &QHeaderView::sectionResized, this, [this](int logicalIdx, int, int newSize) {
        if (m_syncing)
            return;
        if (logicalIdx < m_frozenCols) {
            m_syncing = true;
            setColumnWidth(logicalIdx, newSize);
            m_syncing = false;
            updateFrozenGeometry();
        }
    });

    // 2. 双向同步纵向滚动条
    connect(verticalScrollBar(), &QAbstractSlider::valueChanged,
            m_frozenView->verticalScrollBar(), &QAbstractSlider::setValue);
    connect(m_frozenView->verticalScrollBar(), &QAbstractSlider::valueChanged,
            verticalScrollBar(), &QAbstractSlider::setValue);

    // 3. 双向同步树节点展开/折叠
    connect(this, &QTreeView::expanded, this, [this](const QModelIndex &idx) {
        if (!m_syncing) {
            m_syncing = true;
            m_frozenView->setExpanded(idx, true);
            m_syncing = false;
        }
    });
    connect(this, &QTreeView::collapsed, this, [this](const QModelIndex &idx) {
        if (!m_syncing) {
            m_syncing = true;
            m_frozenView->setExpanded(idx, false);
            m_syncing = false;
        }
    });
    connect(m_frozenView, &QTreeView::expanded, this, [this](const QModelIndex &idx) {
        if (!m_syncing) {
            m_syncing = true;
            setExpanded(idx, true);
            m_syncing = false;
        }
    });
    connect(m_frozenView, &QTreeView::collapsed, this, [this](const QModelIndex &idx) {
        if (!m_syncing) {
            m_syncing = true;
            setExpanded(idx, false);
            m_syncing = false;
        }
    });

    // 4. 水平滚动条显示/隐藏时刷新高度
    connect(horizontalScrollBar(), &QAbstractSlider::rangeChanged, this, [this]() {
        updateFrozenGeometry();
    });
}

void FrozenColumnTreeWidget::setFrozenColumnCount(int count)
{
    m_frozenCols = qMax(0, count);
    syncFrozenColumns();
}

void FrozenColumnTreeWidget::syncFrozenColumns()
{
    m_frozenView->setIndentation(indentation());
    m_frozenView->setAlternatingRowColors(alternatingRowColors());

    const int cols = columnCount();
    m_syncing = true;
    for (int c = 0; c < cols; ++c) {
        header()->setSectionResizeMode(c, QHeaderView::Interactive);
        m_frozenView->header()->setSectionResizeMode(c, QHeaderView::Interactive);
        m_frozenView->setColumnHidden(c, c >= m_frozenCols);
        if (c < m_frozenCols)
            m_frozenView->setColumnWidth(c, columnWidth(c));
    }
    m_syncing = false;
    m_frozenView->setVisible(m_frozenCols > 0 && cols > 0);
    updateFrozenGeometry();
}

void FrozenColumnTreeWidget::expandAllSynced()
{
    m_syncing = true;
    expandAll();
    m_frozenView->expandAll();
    m_syncing = false;
    updateFrozenGeometry();
}

void FrozenColumnTreeWidget::resizeEvent(QResizeEvent *event)
{
    QTreeWidget::resizeEvent(event);
    updateFrozenGeometry();
}

void FrozenColumnTreeWidget::scrollTo(const QModelIndex &index, ScrollHint hint)
{
    if (index.column() >= m_frozenCols)
        QTreeWidget::scrollTo(index, hint);
}

QModelIndex FrozenColumnTreeWidget::moveCursor(CursorAction cursorAction, Qt::KeyboardModifiers modifiers)
{
    const QModelIndex current = QTreeWidget::moveCursor(cursorAction, modifiers);
    if (cursorAction == MoveLeft && current.column() >= m_frozenCols) {
        const int newX = visualRect(current).topLeft().x();
        int frozenW = 0;
        for (int c = 0; c < m_frozenCols && c < columnCount(); ++c)
            frozenW += columnWidth(c);
        if (newX < frozenW) {
            const int newVal = horizontalScrollBar()->value() + newX - frozenW;
            horizontalScrollBar()->setValue(newVal);
        }
    }
    return current;
}

void FrozenColumnTreeWidget::updateFrozenGeometry()
{
    if (m_frozenCols <= 0 || columnCount() == 0) {
        m_frozenView->hide();
        return;
    }
    int frozenW = 0;
    const int limit = qMin(m_frozenCols, columnCount());
    for (int c = 0; c < limit; ++c)
        frozenW += columnWidth(c);

    const int fw = frameWidth();
    const int headerH = header()->isHidden() ? 0 : header()->height();
    const int h = viewport()->height() + headerH;
    m_frozenView->setGeometry(fw, fw, frozenW + 1, h);
    m_frozenView->show();
}

} // namespace tw
