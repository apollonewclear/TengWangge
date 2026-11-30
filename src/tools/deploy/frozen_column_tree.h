#pragma once

#include <QTreeWidget>

class QTreeView;

namespace tw {

// 支持全列自由拖拽调宽、横纵滚动条与“左侧固定列 + 顶部固定表头”的多级树表控件。
// 横向滚动时前 frozenColumnCount 列保持固定不动，纵向滚动时表头行保持固定不动。
class FrozenColumnTreeWidget : public QTreeWidget
{
    Q_OBJECT

public:
    explicit FrozenColumnTreeWidget(int frozenColumnCount = 2, QWidget *parent = nullptr);

    void setFrozenColumnCount(int count);
    int frozenColumnCount() const { return m_frozenCols; }

    // 同步列配置与展开状态（在 setHeaderLabels / clear / expandAll 后调用）。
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

} // namespace tw
