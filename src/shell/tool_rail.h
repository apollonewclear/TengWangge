#pragma once

#include "core/tool_info.h"

#include <QListWidget>
#include <QSet>
#include <QStringList>
#include <QVector>

namespace tw {

// 左侧可折叠垂直工具导航栏（面向 20+ 工具模块）：
// - 展开态（188px）：显示 20x20 双色 SVG 图标 + 完整中文名 + 常用置顶星标，支持按“全部 / 常用 / 最近”过滤；
// - 折叠态（52px）：VS Code Activity Bar 风格极窄图标栏，释放全部横向空间给业务工作区；
// - 保持 item(i) 与工具注册索引 1:1 对应，零破坏兼容键盘导航、无障碍与自动化测试。
class ToolRail : public QListWidget
{
    Q_OBJECT

public:
    enum Role {
        IconKeyRole = Qt::UserRole + 1,
        AvailableRole,
        ShortcutRole,
        SummaryRole,
        ToolIdRole,
        CategoryRole,
        PinnedRole,
        BusyRole,
        BusyReasonRole,
    };

    enum class FilterMode {
        All,
        Pinned,
        Recent,
    };

    static constexpr int kExpandedWidth = 188;
    static constexpr int kCollapsedWidth = 52;

    explicit ToolRail(QWidget *parent = nullptr);

    void setTools(const QVector<ToolInfo> &tools);
    void setAvailable(int index, bool available, const QString &reason = QString());
    bool isAvailable(int index) const;
    void setToolBusy(int index, bool busy, const QString &reason = QString());
    bool isToolBusy(int index) const;

    void setCollapsed(bool collapsed);
    bool isCollapsed() const { return m_collapsed; }

    void setFilterMode(FilterMode mode);
    FilterMode filterMode() const { return m_filterMode; }

    void setPinnedToolIds(const QStringList &ids);
    QStringList pinnedToolIds() const;
    bool isToolPinned(const QString &toolId) const;
    void togglePin(const QString &toolId);

    void setRecentToolIds(const QStringList &ids);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    void pinToggled(const QString &toolId, bool pinned);
    void openInSplitRequested(int index);

protected:
    void keyPressEvent(QKeyEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;

private:
    void applyFilter();
    void updateItemSizes();

    bool m_collapsed = false;
    FilterMode m_filterMode = FilterMode::All;
    QSet<QString> m_pinnedIds;
    QStringList m_recentIds;
};

} // namespace tw
