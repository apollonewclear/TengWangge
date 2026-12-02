#include "shell/frozen_views.h"

#include <QHeaderView>
#include <QResizeEvent>
#include <QScrollBar>
#include <QTableView>
#include <QTreeView>

namespace tw {

// ============================================================================
// FrozenColumnTreeWidget
// ============================================================================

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
    m_frozenView->setFont(font());
    m_frozenView->header()->setFont(header()->font());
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

    connect(verticalScrollBar(), &QAbstractSlider::valueChanged,
            m_frozenView->verticalScrollBar(), &QAbstractSlider::setValue);
    connect(m_frozenView->verticalScrollBar(), &QAbstractSlider::valueChanged,
            verticalScrollBar(), &QAbstractSlider::setValue);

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
    m_frozenView->setFont(font());
    m_frozenView->header()->setFont(header()->font());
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

// ============================================================================
// FrozenColumnTableWidget
// ============================================================================

FrozenColumnTableWidget::FrozenColumnTableWidget(int frozenColumnCount, QWidget *parent)
    : QTableWidget(parent)
    , m_frozenCols(qMax(0, frozenColumnCount))
    , m_frozenView(new QTableView(this))
{
    setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    horizontalHeader()->setStretchLastSection(false);

    m_frozenView->setModel(model());
    m_frozenView->setSelectionModel(selectionModel());
    m_frozenView->setFont(font());
    m_frozenView->horizontalHeader()->setFont(horizontalHeader()->font());
    m_frozenView->setFocusPolicy(Qt::NoFocus);
    m_frozenView->setFrameShape(QFrame::NoFrame);
    m_frozenView->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_frozenView->setSelectionMode(QAbstractItemView::SingleSelection);
    m_frozenView->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_frozenView->setShowGrid(true);
    m_frozenView->verticalHeader()->setVisible(false);
    m_frozenView->horizontalHeader()->setHighlightSections(false);
    m_frozenView->horizontalHeader()->setStretchLastSection(false);
    m_frozenView->horizontalHeader()->setDefaultAlignment(Qt::AlignVCenter | Qt::AlignLeft);
    m_frozenView->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_frozenView->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_frozenView->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_frozenView->setStyleSheet(QStringLiteral(
        "QTableView { border: none; border-right: 1px solid #c2ccd8; }"));

    viewport()->stackUnder(m_frozenView);
    m_frozenView->show();

    connect(horizontalHeader(), &QHeaderView::sectionResized, this, [this](int logicalIdx, int, int newSize) {
        if (m_syncing)
            return;
        if (logicalIdx < m_frozenCols) {
            m_syncing = true;
            m_frozenView->setColumnWidth(logicalIdx, newSize);
            m_syncing = false;
            updateFrozenGeometry();
        }
    });
    connect(m_frozenView->horizontalHeader(), &QHeaderView::sectionResized, this,
            [this](int logicalIdx, int, int newSize) {
                if (m_syncing)
                    return;
                if (logicalIdx < m_frozenCols) {
                    m_syncing = true;
                    setColumnWidth(logicalIdx, newSize);
                    m_syncing = false;
                    updateFrozenGeometry();
                }
            });
    connect(verticalHeader(), &QHeaderView::sectionResized, this, [this](int logicalIdx, int, int newSize) {
        m_frozenView->setRowHeight(logicalIdx, newSize);
    });
    connect(verticalScrollBar(), &QAbstractSlider::valueChanged,
            m_frozenView->verticalScrollBar(), &QAbstractSlider::setValue);
    connect(m_frozenView->verticalScrollBar(), &QAbstractSlider::valueChanged,
            verticalScrollBar(), &QAbstractSlider::setValue);
    connect(horizontalScrollBar(), &QAbstractSlider::rangeChanged, this, [this]() {
        updateFrozenGeometry();
    });
}

void FrozenColumnTableWidget::setFrozenColumnCount(int count)
{
    m_frozenCols = qMax(0, count);
    syncFrozenColumns();
}

void FrozenColumnTableWidget::syncFrozenColumns()
{
    m_frozenView->setFont(font());
    m_frozenView->horizontalHeader()->setFont(horizontalHeader()->font());
    m_frozenView->setAlternatingRowColors(alternatingRowColors());
    m_frozenView->setShowGrid(showGrid());
    m_frozenView->verticalHeader()->setDefaultSectionSize(verticalHeader()->defaultSectionSize());
    m_frozenView->setSelectionBehavior(selectionBehavior());
    m_frozenView->setSelectionMode(selectionMode());
    m_frozenView->setEditTriggers(editTriggers());
    m_frozenView->setFocusPolicy(editTriggers() == QAbstractItemView::NoEditTriggers
                                     ? Qt::NoFocus
                                     : Qt::StrongFocus);

    const int cols = columnCount();
    m_syncing = true;
    for (int c = 0; c < cols; ++c) {
        horizontalHeader()->setSectionResizeMode(c, QHeaderView::Interactive);
        m_frozenView->horizontalHeader()->setSectionResizeMode(c, QHeaderView::Interactive);
        m_frozenView->setColumnHidden(c, c >= m_frozenCols);
        if (c < m_frozenCols)
            m_frozenView->setColumnWidth(c, columnWidth(c));
    }
    m_syncing = false;
    m_frozenView->setVisible(m_frozenCols > 0 && cols > 0);
    updateFrozenGeometry();
}

void FrozenColumnTableWidget::editCell(int row, int column)
{
    if (row < 0 || row >= rowCount() || column < 0 || column >= columnCount())
        return;
    setCurrentCell(row, column);
    const QModelIndex idx = model()->index(row, column);
    if (column < m_frozenCols && m_frozenView->isVisible()) {
        m_frozenView->setCurrentIndex(idx);
        m_frozenView->setFocus();
        m_frozenView->edit(idx);
    } else {
        setFocus();
        QTableWidget::edit(idx);
    }
}

void FrozenColumnTableWidget::resizeEvent(QResizeEvent *event)
{
    QTableWidget::resizeEvent(event);
    updateFrozenGeometry();
}

void FrozenColumnTableWidget::scrollTo(const QModelIndex &index, ScrollHint hint)
{
    if (index.column() >= m_frozenCols)
        QTableWidget::scrollTo(index, hint);
}

QModelIndex FrozenColumnTableWidget::moveCursor(CursorAction cursorAction, Qt::KeyboardModifiers modifiers)
{
    const QModelIndex current = QTableWidget::moveCursor(cursorAction, modifiers);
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

void FrozenColumnTableWidget::updateFrozenGeometry()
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
    const int headerH = horizontalHeader()->isHidden() ? 0 : horizontalHeader()->height();
    const int h = viewport()->height() + headerH;
    m_frozenView->setGeometry(fw, fw, frozenW + 1, h);
    m_frozenView->show();
}

} // namespace tw
