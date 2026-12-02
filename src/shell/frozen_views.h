#pragma once

#include <QTableWidget>
#include <QTreeWidget>

class QTableView;
class QTreeView;

namespace tw {

// 平台级多列冻结树表控件：
// - 全列支持鼠标自由拖拽调宽（QHeaderView::Interactive）
// - 超长自动出现横纵像素级滚动条
// - 横向滚动时固定左侧前 frozenColumnCount 列，纵向滚动时表头行固定不动
class FrozenColumnTreeWidget : public QTreeWidget
{
    Q_OBJECT

public:
    explicit FrozenColumnTreeWidget(int frozenColumnCount = 2, QWidget *parent = nullptr);

    void setFrozenColumnCount(int count);
    int frozenColumnCount() const { return m_frozenCols; }

    void syncFrozenColumns();
    void expandAllSynced();
    QTreeView *frozenView() const { return m_frozenView; }

protected:
    void resizeEvent(QResizeEvent *event) override;
    void scrollTo(const QModelIndex &index, ScrollHint hint = EnsureVisible) override;
    QModelIndex moveCursor(CursorAction cursorAction, Qt::KeyboardModifiers modifiers) override;

private:
    void updateFrozenGeometry();

    int m_frozenCols = 2;
    QTreeView *m_frozenView = nullptr;
    bool m_syncing = false;
};

// 平台级多列冻结数据表格控件：
// - 全列支持鼠标自由拖拽调宽（QHeaderView::Interactive）
// - 超长自动出现横纵像素级滚动条
// - 横向滚动时固定左侧前 frozenColumnCount 列，纵向滚动时表头行固定不动
class FrozenColumnTableWidget : public QTableWidget
{
    Q_OBJECT

public:
    explicit FrozenColumnTableWidget(int frozenColumnCount = 2, QWidget *parent = nullptr);

    void setFrozenColumnCount(int count);
    int frozenColumnCount() const { return m_frozenCols; }

    void syncFrozenColumns();
    void editCell(int row, int column);
    QTableView *frozenView() const { return m_frozenView; }

protected:
    void resizeEvent(QResizeEvent *event) override;
    void scrollTo(const QModelIndex &index, ScrollHint hint = EnsureVisible) override;
    QModelIndex moveCursor(CursorAction cursorAction, Qt::KeyboardModifiers modifiers) override;

private:
    void updateFrozenGeometry();

    int m_frozenCols = 2;
    QTableView *m_frozenView = nullptr;
    bool m_syncing = false;
};

} // namespace tw
