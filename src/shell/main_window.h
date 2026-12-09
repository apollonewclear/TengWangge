#pragma once

#include "core/platform_services.h"
#include "core/shell_config.h"
#include "shell/theme.h"
#include "shell/tool_registry.h"

#include <QHash>
#include <QMainWindow>
#include <QPointer>

#include <functional>
#include <memory>

class QButtonGroup;
class QComboBox;
class QFrame;
class QLabel;
class QPushButton;
class QSplitter;
class QStackedWidget;
class QTabBar;
class QToolButton;
class QVBoxLayout;

namespace tw {

class AiCopilotPanel;
class LogPanel;
class StatusStrip;
class ToolHost;
class ToolHubView;
class ToolRail;
class ToolView;

// 外壳主窗口：两层导航。
//   第一层  顶部大图标模块栏（ToolRail）选择“用哪个工具”；
//   第二层  工具自己的紧凑页面条（ToolView 内的 QTabBar，单页面自动隐藏）选择“工具里的哪一页”。
// 底部是常驻极简消息框与实时运行时长状态栏。
//
// MainWindow 拥有 PlatformServices 和 ToolRegistry，并保证销毁顺序：
// 先让工具 shutdown、销毁所有页面，再销毁工具对象，最后销毁平台服务。
class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    MainWindow(std::unique_ptr<PlatformServices> platform, ToolRegistry registry,
               QWidget *parent = nullptr, const QString &initialToolId = QString());
    ~MainWindow() override;

    // ---- 导航 ----
    int toolCount() const;
    int currentToolIndex() const;
    QString currentToolId() const;
    ToolView *currentView() const;
    bool navigationLocked() const;

    // 导航被锁定时返回 false。
    bool selectTool(int index);
    bool selectToolById(const QString &toolId);
    bool stepTool(int delta);                 // 到头不循环
    bool selectPage(int index);               // 当前工具内
    bool selectPageById(const QString &pageId);
    bool stepPage(int delta);
    void cycleFocus();                        // F6：工具栏 → 页面条 → 页面 → 日志

    void setLogPanelVisible(bool visible);
    bool isLogPanelVisible() const;

    // 面向 20+ 工具模块的「工具中心」、Ctrl+K 速搜、可折叠左侧栏与顶部多标签工作区。
    void showToolHub(bool visible);
    bool isToolHubVisible() const;
    void openQuickLauncher();
    ToolHubView *toolHub() const { return m_hubView; }

    void setSidebarCollapsed(bool collapsed);
    bool isSidebarCollapsed() const;
    int openToolTabCount() const;
    void closeToolTab(int tabIndex);
    QStringList recentToolIds() const { return m_recentToolIds; }

    // 左右双栏分屏工作区（任意两个工具并排对照）
    bool isSplitViewActive() const;
    int splitToolIndex() const { return m_splitToolIndex; }
    QString splitToolId() const;
    bool openSplitTool(int index);
    bool openSplitToolById(const QString &toolId);
    void closeSplitView();
    void swapSplitPanes();
    bool isToolBusy(const QString &toolId) const;

    // AI 智能运维副驾侧边栏 (Ctrl+J)
    void setAiCopilotVisible(bool visible);
    bool isAiCopilotVisible() const;
    AiCopilotPanel *aiCopilotPanel() const { return m_aiCopilot; }

    void setAppearance(ThemeMode mode, UiDensity density);
    ThemeMode themeMode() const { return m_themeMode; }
    UiDensity uiDensity() const { return m_uiDensity; }
    bool executeGlobalCommand(const QString &commandId);

    // 会话状态持久化（窗口尺寸、日志展开状态/高度、上次选中工具与各工具页面）。
    SessionState captureSessionState() const;
    void applySessionState(const SessionState &state, bool restoreGeometry = true,
                           bool restoreTool = true);
    bool loadSessionState(bool restoreGeometry = true, bool restoreTool = true);
    bool saveSessionState(QString *error = nullptr) const;

    // 有任务持有导航锁时关闭窗口会先调用它；返回 false 取消关闭。
    // 默认弹出确认框。测试里替换成固定返回值。
    void setCloseGuard(std::function<bool(const QString &reason)> guard);

    // ---- 部件与服务（供测试和少量宿主代码使用）----
    PlatformServices *platform() const { return m_platform.get(); }
    ToolHost *toolHost() const { return m_host; }
    ToolRail *toolRail() const { return m_rail; }
    StatusStrip *statusStrip() const { return m_status; }
    LogPanel *logPanel() const { return m_log; }
    QStackedWidget *toolStack() const { return m_stack; }

    static QString shortcutHelpText();

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    void buildUi();
    void installShortcuts();
    void connectServices();
    void onRailRowChanged(int row);
    void onViewCreated(int index);
    void refreshChrome();
    void refreshStatus();
    void refreshNavigationLock();
    void refreshActionIcons();
    void syncRailSelection();
    void syncOpenToolTabs();
    void recordRecentTool(const QString &toolId);
    void showShortcutHelp();
    void showMoreToolsMenu();
    void syncSplitCombo();
    void handleToolIntent(const ToolIntent &intent);
    int pickDefaultSplitToolIndex() const;

    // 声明顺序即销毁顺序的反序：平台最后销毁。
    std::unique_ptr<PlatformServices> m_platform;
    ToolRegistry m_registry;

    ToolHost *m_host = nullptr;
    QFrame *m_sidebar = nullptr;
    QWidget *m_sidebarFilterBar = nullptr;
    QButtonGroup *m_sidebarFilterGroup = nullptr;
    QToolButton *m_sidebarToggleBtn = nullptr;
    ToolRail *m_rail = nullptr;
    QTabBar *m_openTabs = nullptr;
    QStackedWidget *m_bodyStack = nullptr;
    QSplitter *m_workSplitter = nullptr;
    ToolHubView *m_hubView = nullptr;
    QStackedWidget *m_stack = nullptr;
    QFrame *m_splitPane = nullptr;
    QComboBox *m_splitToolCombo = nullptr;
    QToolButton *m_splitSwapBtn = nullptr;
    QToolButton *m_splitCloseBtn = nullptr;
    QWidget *m_splitContentHost = nullptr;
    QVBoxLayout *m_splitContentLayout = nullptr;
    QPointer<QWidget> m_splitWidget;
    int m_splitToolIndex = -1;
    bool m_syncingSplitCombo = false;
    QSplitter *m_splitter = nullptr;
    QSplitter *m_aiSplitter = nullptr;
    LogPanel *m_log = nullptr;
    StatusStrip *m_status = nullptr;
    QLabel *m_crumbTool = nullptr;
    QLabel *m_crumbSep = nullptr;
    QLabel *m_crumbPage = nullptr;
    QToolButton *m_hubBtn = nullptr;
    QToolButton *m_moreToolsBtn = nullptr;
    QPushButton *m_quickSearchBtn = nullptr;
    QToolButton *m_topAiBtn = nullptr;
    QToolButton *m_topSplitBtn = nullptr;
    QToolButton *m_topThemeBtn = nullptr;
    QToolButton *m_topLogBtn = nullptr;
    QToolButton *m_topHelpBtn = nullptr;
    QToolButton *m_topExitBtn = nullptr;
    AiCopilotPanel *m_aiCopilot = nullptr;

    QPointer<QWidget> m_focusBeforeLock;
    std::function<bool(const QString &)> m_closeGuard;
    QHash<QString, QString> m_savedToolPages;
    QVector<int> m_openToolIndices;
    QStringList m_recentToolIds;
    ThemeMode m_themeMode = ThemeMode::Dark;
    UiDensity m_uiDensity = UiDensity::Standard;
    int m_preferredLogHeight = 0;
    bool m_hasPinnedOverride = false;
    bool m_syncingRail = false;
    bool m_syncingTabs = false;
    bool m_tornDown = false;
};

} // namespace tw
