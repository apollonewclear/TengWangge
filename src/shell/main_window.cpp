#include "shell/main_window.h"

#include "core/app_info.h"
#include "shell/ai_copilot_panel.h"
#include "shell/icon_factory.h"
#include "shell/log_panel.h"
#include "shell/page_chrome.h"
#include "shell/quick_launcher.h"
#include "shell/status_strip.h"
#include "shell/theme.h"
#include "shell/tool_host.h"
#include "shell/tool_hub_view.h"
#include "shell/tool_rail.h"
#include "shell/tool_view.h"

#include <QApplication>
#include <QButtonGroup>
#include <QCloseEvent>
#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMap>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QShortcut>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QSysInfo>
#include <QTabBar>
#include <QToolButton>
#include <QVariantAnimation>
#include <QVBoxLayout>

namespace tw {
namespace {

QWidget *firstFocusable(QWidget *root)
{
    if (!root)
        return nullptr;
    QWidget *w = root;
    for (int i = 0; i < 500; ++i) {
        w = w->nextInFocusChain();
        if (!w || w == root)
            break;
        if (root->isAncestorOf(w) && w->isEnabled() && w->isVisibleTo(root->window())
            && (w->focusPolicy() & Qt::TabFocus))
            return w;
    }
    return (root->focusPolicy() & Qt::TabFocus) ? root : nullptr;
}

} // namespace

MainWindow::MainWindow(std::unique_ptr<PlatformServices> platform, ToolRegistry registry,
                       QWidget *parent, const QString &initialToolId)
    : QMainWindow(parent)
    , m_platform(std::move(platform))
    , m_registry(std::move(registry))
{
    Q_ASSERT(m_platform);

    setObjectName(QStringLiteral("mainWindow"));
    setWindowTitle(AppInfo::productName());
    setWindowIcon(IconFactory::appIcon());
    resize(1180, 740);
    setMinimumSize(900, 560);
    Theme::setActive(m_themeMode, m_uiDensity);
    if (qApp)
        qApp->setPalette(Theme::workbench().palette());
    setPalette(Theme::workbench().palette());
    setStyleSheet(Theme::workbench().styleSheet());

    buildUi();

    m_host = new ToolHost(&m_registry, m_platform.get(), this, m_stack, this);
    connectServices();

    ToolServices self = m_platform->servicesFor(QString());
    self.logInfo(QStringLiteral("平台启动完成：%1 %2").arg(AppInfo::productName(), AppInfo::version()));
    self.logInfo(QStringLiteral("隔离数据目录：%1").arg(m_platform->paths().root()));

    m_host->initializeAll();

    QVector<ToolInfo> infos;
    for (int i = 0; i < m_host->count(); ++i)
        infos.append(m_host->info(i));
    m_rail->setTools(infos);
    m_hubView->setTools(infos);
    syncSplitCombo();
    m_moreToolsBtn->setVisible(infos.size() > 6);
    for (int i = 0; i < m_host->count(); ++i) {
        if (m_host->state(i) == ToolHost::State::Failed) {
            m_rail->setAvailable(i, false, m_host->error(i));
            m_hubView->setAvailable(i, false, m_host->error(i));
        }
    }
    self.logInfo(QStringLiteral("加载全部工具模块完成（共 %1 项）").arg(infos.size()));

    installShortcuts();

    if (m_host->count() == 0) {
        auto *empty = new QWidget;
        empty->setObjectName(QStringLiteral("emptyView"));
        empty->setAttribute(Qt::WA_StyledBackground, true);
        auto *layout = new QVBoxLayout(empty);
        auto *label = new QLabel(QStringLiteral("尚未安装任何工具"));
        label->setObjectName(QStringLiteral("emptyTitle"));
        label->setAlignment(Qt::AlignCenter);
        layout->addWidget(label);
        m_stack->addWidget(empty);
        refreshChrome();
        return;
    }

    int first = -1;
    if (!initialToolId.isEmpty())
        first = m_registry.indexOf(initialToolId);
    if (first < 0) {
        first = 0;
        for (int i = 0; i < m_host->count(); ++i) {
            if (m_host->state(i) == ToolHost::State::Ready) {
                first = i;
                break;
            }
        }
    }
    selectTool(first);
    refreshNavigationLock();

    // 默认常驻紧凑消息日志区（~110px，1:1 对齐参考图底部常驻消息框）
    setLogPanelVisible(true);
    m_splitter->setSizes({600, 112});
}

MainWindow::~MainWindow()
{
    m_tornDown = true;
    m_platform->status()->disconnect(this);
    m_platform->gate()->disconnect(this);

    closeSplitView();
    if (m_host)
        m_host->shutdown();
    delete takeCentralWidget();
    delete m_host;
    m_host = nullptr;
}

void MainWindow::buildUi()
{
    const Theme &theme = Theme::workbench();

    auto *central = new QWidget;
    central->setObjectName(QStringLiteral("centralArea"));
    auto *root = new QVBoxLayout(central);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // 顶部 2px 极光霓虹能量灯带
    auto *auroraStrip = new QFrame;
    auroraStrip->setObjectName(QStringLiteral("auroraTopStrip"));
    auroraStrip->setFixedHeight(2);
    root->addWidget(auroraStrip);

    // ---- 44px 顶部精简工作区栏（左：侧栏折叠 + 已打开工具多标签条；右：分类菜单 + Ctrl+K 速搜 + 日志/帮助/退出）----
    auto *top = new QFrame;
    top->setObjectName(QStringLiteral("topBar"));
    top->setFixedHeight(44);
    auto *topLayout = new QHBoxLayout(top);
    topLayout->setContentsMargins(8, 4, 10, 4);
    topLayout->setSpacing(6);

    auto makeCompactAction = [&](const QString &text, const QString &iconKey,
                                 const QString &tip, bool checkable) {
        auto *btn = new QToolButton;
        btn->setObjectName(QStringLiteral("topActionBtn"));
        btn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        btn->setIcon(IconFactory::icon(iconKey, theme.primary, theme.primary,
                                       theme.disabledText, theme.accent));
        btn->setIconSize(QSize(16, 16));
        btn->setFixedHeight(30);
        btn->setText(text);
        btn->setCheckable(checkable);
        btn->setFocusPolicy(Qt::NoFocus);
        btn->setToolTip(tip);
        return btn;
    };

    m_sidebarToggleBtn = new QToolButton;
    m_sidebarToggleBtn->setObjectName(QStringLiteral("sidebarToggleBtn"));
    m_sidebarToggleBtn->setText(QStringLiteral("☰"));
    m_sidebarToggleBtn->setFixedSize(30, 30);
    m_sidebarToggleBtn->setFocusPolicy(Qt::NoFocus);
    m_sidebarToggleBtn->setToolTip(QStringLiteral("展开 / 折叠左侧工具导航栏 (Ctrl+B)"));

    m_openTabs = new QTabBar;
    m_openTabs->setObjectName(QStringLiteral("openToolTabs"));
    m_openTabs->setDocumentMode(true);
    m_openTabs->setExpanding(false);
    m_openTabs->setMovable(true);
    m_openTabs->setTabsClosable(true);
    m_openTabs->setElideMode(Qt::ElideRight);
    m_openTabs->setUsesScrollButtons(true);
    m_openTabs->setDrawBase(false);
    m_openTabs->setIconSize(QSize(15, 15));
    m_openTabs->setFocusPolicy(Qt::NoFocus);
    m_openTabs->setContextMenuPolicy(Qt::CustomContextMenu);

    m_moreToolsBtn = new QToolButton;
    m_moreToolsBtn->setObjectName(QStringLiteral("moreToolsBtn"));
    m_moreToolsBtn->setText(QStringLiteral("»"));
    m_moreToolsBtn->setToolTip(QStringLiteral("按业务分类快速选择工具模块"));
    m_moreToolsBtn->setFixedSize(26, 28);
    m_moreToolsBtn->setFocusPolicy(Qt::NoFocus);
    m_moreToolsBtn->hide();

    // 保留无障碍/状态元数据标签（隐藏显示，兼容路径查询）
    m_crumbTool = new QLabel(top);
    m_crumbTool->setObjectName(QStringLiteral("breadcrumbTool"));
    m_crumbTool->hide();
    m_crumbSep = new QLabel(QStringLiteral("›"), top);
    m_crumbSep->setObjectName(QStringLiteral("breadcrumbSep"));
    m_crumbSep->hide();
    m_crumbPage = new QLabel(top);
    m_crumbPage->setObjectName(QStringLiteral("breadcrumbPage"));
    m_crumbPage->hide();

    m_quickSearchBtn = new QPushButton(QStringLiteral(" 速搜  Ctrl+K"));
    m_quickSearchBtn->setObjectName(QStringLiteral("quickSearchBtn"));
    m_quickSearchBtn->setIcon(IconFactory::icon(QStringLiteral("search"), theme.primary, theme.primary,
                                                theme.disabledText, theme.accent));
    m_quickSearchBtn->setIconSize(QSize(14, 14));
    m_quickSearchBtn->setFixedWidth(132);
    m_quickSearchBtn->setFocusPolicy(Qt::NoFocus);
    m_quickSearchBtn->setToolTip(QStringLiteral("快速搜索并切换任意工具模块（支持拼音首字母）(Ctrl+K)"));

    m_topAiBtn = new QToolButton;
    m_topAiBtn->setObjectName(QStringLiteral("aiCopilotToggleBtn"));
    m_topAiBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_topAiBtn->setIcon(IconFactory::icon(QStringLiteral("ai"), QColor(0xff, 0xff, 0xff), QColor(0xff, 0xff, 0xff),
                                          theme.disabledText, QColor(0x38, 0xbd, 0xf8)));
    m_topAiBtn->setIconSize(QSize(15, 15));
    m_topAiBtn->setFixedHeight(30);
    m_topAiBtn->setText(QStringLiteral(" AI 副驾"));
    m_topAiBtn->setCheckable(true);
    m_topAiBtn->setFocusPolicy(Qt::NoFocus);
    m_topAiBtn->setToolTip(QStringLiteral("开启 / 收起 AI 智能运维副驾侧边栏 (Ctrl+J)"));

    m_topSplitBtn = makeCompactAction(QStringLiteral("分屏"), QStringLiteral("compare"),
                                      QStringLiteral("开启 / 关闭左右双栏分屏对照工作区 (Ctrl+\\)"), true);
    m_topThemeBtn = makeCompactAction(QStringLiteral("深色"), QStringLiteral("overview"),
                                      QStringLiteral("切换浅色工业风 / 深色护眼主题 (Ctrl+Shift+T)"), true);
    m_topThemeBtn->setChecked(Theme::activeMode() == ThemeMode::Dark);
    m_topThemeBtn->setText(Theme::activeMode() == ThemeMode::Dark ? QStringLiteral("浅色") : QStringLiteral("深色"));
    m_topLogBtn = makeCompactAction(QStringLiteral("日志"), QStringLiteral("log"),
                                    QStringLiteral("显示/隐藏底部消息日志 (Ctrl+L)"), true);
    m_topHelpBtn = makeCompactAction(QStringLiteral("帮助"), QStringLiteral("help"),
                                     QStringLiteral("查看键盘快捷键与操作说明 (F1)"), false);
    m_topExitBtn = makeCompactAction(QStringLiteral("退出"), QStringLiteral("exit"),
                                     QStringLiteral("安全退出程序"), false);

    topLayout->addWidget(m_sidebarToggleBtn, 0, Qt::AlignVCenter);
    topLayout->addWidget(m_openTabs, 1, Qt::AlignVCenter);
    topLayout->addWidget(m_moreToolsBtn, 0, Qt::AlignVCenter);
    topLayout->addSpacing(4);
    topLayout->addWidget(m_quickSearchBtn, 0, Qt::AlignVCenter);
    topLayout->addWidget(m_topAiBtn, 0, Qt::AlignVCenter);
    topLayout->addWidget(m_topSplitBtn, 0, Qt::AlignVCenter);
    topLayout->addWidget(m_topThemeBtn, 0, Qt::AlignVCenter);
    topLayout->addWidget(m_topLogBtn, 0, Qt::AlignVCenter);
    topLayout->addWidget(m_topHelpBtn, 0, Qt::AlignVCenter);
    topLayout->addWidget(m_topExitBtn, 0, Qt::AlignVCenter);
    root->addWidget(top);

    // ---- 主体区：左侧可折叠分类导航栏 + 右侧主工作区（工具栈/工具中心 + 底部日志抽屉）----
    auto *workspace = new QWidget;
    workspace->setObjectName(QStringLiteral("workspaceArea"));
    workspace->setAttribute(Qt::WA_StyledBackground, true);
    auto *wsLayout = new QHBoxLayout(workspace);
    wsLayout->setContentsMargins(0, 0, 0, 0);
    wsLayout->setSpacing(0);

    m_sidebar = new QFrame;
    m_sidebar->setObjectName(QStringLiteral("sidebar"));
    m_sidebar->setFixedWidth(ToolRail::kExpandedWidth);
    auto *sideLayout = new QVBoxLayout(m_sidebar);
    sideLayout->setContentsMargins(0, 6, 0, 6);
    sideLayout->setSpacing(4);

    // 侧栏顶部视图筛选条（全部 / 常用 / 最近），展开态显示、折叠态自动隐藏
    m_sidebarFilterBar = new QWidget(m_sidebar);
    m_sidebarFilterBar->setObjectName(QStringLiteral("sidebarFilterBar"));
    auto *filterLay = new QHBoxLayout(m_sidebarFilterBar);
    filterLay->setContentsMargins(8, 0, 8, 4);
    filterLay->setSpacing(4);
    m_sidebarFilterGroup = new QButtonGroup(this);
    m_sidebarFilterGroup->setExclusive(true);
    auto makeFilterBtn = [&](const QString &label, int id, bool checked) {
        auto *b = new QPushButton(label, m_sidebarFilterBar);
        b->setObjectName(QStringLiteral("sidebarFilterBtn"));
        b->setCheckable(true);
        b->setChecked(checked);
        b->setFocusPolicy(Qt::NoFocus);
        m_sidebarFilterGroup->addButton(b, id);
        filterLay->addWidget(b, 1);
    };
    makeFilterBtn(QStringLiteral("全部"), static_cast<int>(ToolRail::FilterMode::All), true);
    makeFilterBtn(QStringLiteral("常用"), static_cast<int>(ToolRail::FilterMode::Pinned), false);
    makeFilterBtn(QStringLiteral("最近"), static_cast<int>(ToolRail::FilterMode::Recent), false);
    sideLayout->addWidget(m_sidebarFilterBar);

    m_rail = new ToolRail(m_sidebar);
    sideLayout->addWidget(m_rail, 1);

    auto *sideSep = new QFrame(m_sidebar);
    sideSep->setObjectName(QStringLiteral("sidebarDivider"));
    sideSep->setFixedHeight(1);
    sideLayout->addWidget(sideSep);

    m_hubBtn = new QToolButton(m_sidebar);
    m_hubBtn->setObjectName(QStringLiteral("sidebarHubBtn"));
    m_hubBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_hubBtn->setIcon(IconFactory::icon(QStringLiteral("hub"), theme.primary, theme.primary,
                                        theme.disabledText, theme.accent));
    m_hubBtn->setIconSize(QSize(18, 18));
    m_hubBtn->setText(QStringLiteral(" 工具中心 (Ctrl+0)"));
    m_hubBtn->setCheckable(true);
    m_hubBtn->setFocusPolicy(Qt::NoFocus);
    m_hubBtn->setFixedHeight(34);
    m_hubBtn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_hubBtn->setToolTip(QStringLiteral("按分类浏览与搜索全部工具模块 (Ctrl+0)"));
    sideLayout->addWidget(m_hubBtn);

    wsLayout->addWidget(m_sidebar, 0);

    m_bodyStack = new QStackedWidget;
    m_bodyStack->setObjectName(QStringLiteral("bodyStack"));
    m_stack = new QStackedWidget;
    m_stack->setObjectName(QStringLiteral("toolStack"));

    // 右侧分屏工作区（默认隐藏，可随时通过 Ctrl+\、顶部“分屏”按钮、右键菜单或跨工具 Intent 打开）
    m_splitPane = new QFrame;
    m_splitPane->setObjectName(QStringLiteral("splitPane"));
    m_splitPane->setAttribute(Qt::WA_StyledBackground, true);
    auto *splitRoot = new QVBoxLayout(m_splitPane);
    splitRoot->setContentsMargins(0, 0, 0, 0);
    splitRoot->setSpacing(0);

    auto *splitHeader = new QFrame(m_splitPane);
    splitHeader->setObjectName(QStringLiteral("splitPaneHeader"));
    splitHeader->setFixedHeight(34);
    auto *splitHeadLay = new QHBoxLayout(splitHeader);
    splitHeadLay->setContentsMargins(10, 3, 8, 3);
    splitHeadLay->setSpacing(6);

    auto *splitTag = new QLabel(QStringLiteral("分屏对照"), splitHeader);
    splitTag->setObjectName(QStringLiteral("splitPaneTag"));

    m_splitToolCombo = new QComboBox(splitHeader);
    m_splitToolCombo->setObjectName(QStringLiteral("splitToolCombo"));
    m_splitToolCombo->setMinimumWidth(140);
    m_splitToolCombo->setFocusPolicy(Qt::NoFocus);

    m_splitSwapBtn = new QToolButton(splitHeader);
    m_splitSwapBtn->setObjectName(QStringLiteral("splitPaneBtn"));
    m_splitSwapBtn->setText(QStringLiteral("⇄"));
    m_splitSwapBtn->setToolTip(QStringLiteral("交换左右分屏工具"));
    m_splitSwapBtn->setFixedSize(26, 24);
    m_splitSwapBtn->setFocusPolicy(Qt::NoFocus);

    m_splitCloseBtn = new QToolButton(splitHeader);
    m_splitCloseBtn->setObjectName(QStringLiteral("splitPaneBtn"));
    m_splitCloseBtn->setText(QStringLiteral("×"));
    m_splitCloseBtn->setToolTip(QStringLiteral("关闭分屏 (Ctrl+\\)"));
    m_splitCloseBtn->setFixedSize(26, 24);
    m_splitCloseBtn->setFocusPolicy(Qt::NoFocus);

    splitHeadLay->addWidget(splitTag);
    splitHeadLay->addWidget(m_splitToolCombo);
    splitHeadLay->addStretch(1);
    splitHeadLay->addWidget(m_splitSwapBtn);
    splitHeadLay->addWidget(m_splitCloseBtn);
    splitRoot->addWidget(splitHeader);

    m_splitContentHost = new QWidget(m_splitPane);
    m_splitContentHost->setObjectName(QStringLiteral("splitContentHost"));
    m_splitContentLayout = new QVBoxLayout(m_splitContentHost);
    m_splitContentLayout->setContentsMargins(0, 0, 0, 0);
    m_splitContentLayout->setSpacing(0);
    splitRoot->addWidget(m_splitContentHost, 1);
    m_splitPane->hide();

    m_workSplitter = ui::makeSplitter(Qt::Horizontal);
    m_workSplitter->setObjectName(QStringLiteral("workSplitter"));
    m_workSplitter->addWidget(m_stack);
    m_workSplitter->addWidget(m_splitPane);
    m_workSplitter->setStretchFactor(0, 1);
    m_workSplitter->setStretchFactor(1, 1);

    m_hubView = new ToolHubView;
    m_bodyStack->addWidget(m_workSplitter);
    m_bodyStack->addWidget(m_hubView);
    m_bodyStack->setCurrentWidget(m_workSplitter);

    m_log = new LogPanel(m_platform->log());
    m_log->hide();

    m_splitter = ui::makeSplitter(Qt::Vertical);
    m_splitter->addWidget(m_bodyStack);
    m_splitter->addWidget(m_log);
    m_splitter->setStretchFactor(0, 1);
    m_splitter->setStretchFactor(1, 0);

    m_aiCopilot = new AiCopilotPanel(m_platform.get(), workspace);
    m_aiCopilot->setMinimumWidth(310);
    m_aiCopilot->setMaximumWidth(520);
    m_aiCopilot->hide();

    m_aiSplitter = ui::makeSplitter(Qt::Horizontal);
    m_aiSplitter->setObjectName(QStringLiteral("aiDockSplitter"));
    m_aiSplitter->setChildrenCollapsible(false);
    m_aiSplitter->addWidget(m_splitter);
    m_aiSplitter->addWidget(m_aiCopilot);
    m_aiSplitter->setStretchFactor(0, 1);
    m_aiSplitter->setStretchFactor(1, 0);
    wsLayout->addWidget(m_aiSplitter, 1);

    root->addWidget(workspace, 1);

    setCentralWidget(central);

    // ---- 26px 底部浅灰状态栏 ----
    m_status = new StatusStrip;
    statusBar()->setSizeGripEnabled(false);
    statusBar()->setFixedHeight(26);
    statusBar()->addWidget(m_status, 1);
}

void MainWindow::connectServices()
{
    connect(m_rail, &QListWidget::currentRowChanged, this, &MainWindow::onRailRowChanged);
    connect(m_rail, &ToolRail::pinToggled, this, [this](const QString &toolId, bool pinned) {
        m_hasPinnedOverride = true;
        const int idx = m_registry.indexOf(toolId);
        const QString title = idx >= 0 ? m_registry.infoAt(idx).title : toolId;
        ui::showToast(this, ui::ToastTone::Info,
                      pinned ? QStringLiteral("已将「%1」置顶到常用栏").arg(title)
                             : QStringLiteral("已将「%1」移出常用栏").arg(title),
                      2000);
    });
    connect(m_rail, &ToolRail::openInSplitRequested, this, [this](int index) {
        openSplitTool(index);
    });
    connect(m_sidebarToggleBtn, &QToolButton::clicked, this, [this]() {
        setSidebarCollapsed(!isSidebarCollapsed());
    });
    connect(m_sidebarFilterGroup, &QButtonGroup::idClicked, this, [this](int id) {
        m_rail->setFilterMode(static_cast<ToolRail::FilterMode>(id));
    });
    connect(m_openTabs, &QTabBar::currentChanged, this, [this](int tabIndex) {
        if (m_syncingTabs || tabIndex < 0 || tabIndex >= m_openToolIndices.size())
            return;
        if (!selectTool(m_openToolIndices.at(tabIndex)))
            syncOpenToolTabs();
    });
    connect(m_openTabs, &QTabBar::tabCloseRequested, this, &MainWindow::closeToolTab);
    connect(m_openTabs, &QTabBar::tabMoved, this, [this](int from, int to) {
        if (m_syncingTabs || from < 0 || to < 0
            || from >= m_openToolIndices.size() || to >= m_openToolIndices.size())
            return;
        m_openToolIndices.move(from, to);
    });
    connect(m_openTabs, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        const int tabIdx = m_openTabs->tabAt(pos);
        if (tabIdx < 0 || tabIdx >= m_openToolIndices.size())
            return;
        const int toolIdx = m_openToolIndices.at(tabIdx);
        QMenu menu(this);
        QAction *splitAct = menu.addAction(QStringLiteral("◫ 在右侧分屏打开"));
        splitAct->setEnabled(toolIdx != currentToolIndex());
        QAction *closeAct = menu.addAction(QStringLiteral("关闭标签"));
        QAction *chosen = menu.exec(m_openTabs->mapToGlobal(pos));
        if (chosen == splitAct)
            openSplitTool(toolIdx);
        else if (chosen == closeAct)
            closeToolTab(tabIdx);
    });
    connect(m_splitToolCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int comboIdx) {
        if (m_syncingSplitCombo || comboIdx < 0)
            return;
        const int targetIdx = m_splitToolCombo->itemData(comboIdx).toInt();
        if (targetIdx >= 0 && targetIdx != m_splitToolIndex) {
            if (targetIdx == currentToolIndex())
                swapSplitPanes();
            else
                openSplitTool(targetIdx);
        }
    });
    connect(m_splitSwapBtn, &QToolButton::clicked, this, &MainWindow::swapSplitPanes);
    connect(m_splitCloseBtn, &QToolButton::clicked, this, &MainWindow::closeSplitView);
    connect(m_host, &ToolHost::viewCreated, this, &MainWindow::onViewCreated);
    connect(m_host, &ToolHost::toolFailed, this, [this](int index, const QString &error) {
        m_rail->setAvailable(index, false, error);
        m_hubView->setAvailable(index, false, error);
    });
    connect(m_hubBtn, &QToolButton::clicked, this, [this](bool checked) {
        showToolHub(checked);
    });
    connect(m_hubView, &ToolHubView::toolActivated, this, [this](int index) {
        selectTool(index);
    });
    connect(m_moreToolsBtn, &QToolButton::clicked, this, &MainWindow::showMoreToolsMenu);
    connect(m_quickSearchBtn, &QPushButton::clicked, this, &MainWindow::openQuickLauncher);
    connect(m_platform->status(), &StatusBoard::changed, this, [this](const QString &toolId) {
        if (toolId == currentToolId())
            refreshStatus();
    });
    connect(m_platform->gate(), &NavigationGate::changed, this, &MainWindow::refreshNavigationLock);
    connect(m_platform.get(), &PlatformServices::navigationRequested, this,
            [this](const QString &fromToolId, const QString &targetToolId, const QString &targetPageId) {
                if (!targetToolId.isEmpty() && !selectToolById(targetToolId)) {
                    m_platform->servicesFor(fromToolId).logWarning(
                        QStringLiteral("请求跳转的目标工具不存在：%1").arg(targetToolId));
                    return;
                }
                if (!targetPageId.isEmpty() && !selectPageById(targetPageId)) {
                    m_platform->servicesFor(fromToolId).logWarning(
                        QStringLiteral("请求跳转的目标页面不可达或当前工具正忙：%1").arg(targetPageId));
                }
            });
    connect(m_platform.get(), &PlatformServices::intentDispatched, this, &MainWindow::handleToolIntent);
    connect(m_status->logToggle(), &QPushButton::toggled, this,
            [this](bool on) { setLogPanelVisible(on); });
    connect(m_topAiBtn, &QToolButton::clicked, this, [this](bool checked) {
        setAiCopilotVisible(checked);
    });
    connect(m_aiCopilot, &AiCopilotPanel::closeRequested, this, [this]() {
        setAiCopilotVisible(false);
    });
    m_aiCopilot->setContextProvider([this]() -> QString {
        if (!m_host)
            return {};
        QString ctx = m_host->toolContextSummary(currentToolIndex());
        if (isSplitViewActive() && m_splitToolIndex >= 0) {
            const QString splitCtx = m_host->toolContextSummary(m_splitToolIndex);
            if (!splitCtx.isEmpty()) {
                if (!ctx.isEmpty())
                    ctx += QStringLiteral("\n\n");
                ctx += QStringLiteral("[右侧分屏：%1]\n%2")
                           .arg(m_host->info(m_splitToolIndex).title, splitCtx);
            }
        }
        return ctx;
    });
    connect(m_topSplitBtn, &QToolButton::clicked, this, [this]() {
        executeGlobalCommand(QStringLiteral("toggle-split"));
    });
    connect(m_topThemeBtn, &QToolButton::clicked, this, [this]() {
        executeGlobalCommand(QStringLiteral("toggle-theme"));
    });
    connect(m_topLogBtn, &QToolButton::toggled, this,
            [this](bool on) { setLogPanelVisible(on); });
    connect(m_topHelpBtn, &QToolButton::clicked, this, &MainWindow::showShortcutHelp);
    connect(m_topExitBtn, &QToolButton::clicked, this, &QWidget::close);
    connect(m_log, &LogPanel::closeRequested, this, [this] {
        setLogPanelVisible(false);
        if (m_rail->isEnabled())
            m_rail->setFocus(Qt::OtherFocusReason);
    });
    connect(m_log, &LogPanel::exported, this, [this](const QString &filePath) {
        m_platform->servicesFor(currentToolId()).showStatus(
            StatusState::Success, QStringLiteral("日志已导出：%1").arg(filePath));
    });
    connect(m_log, &LogPanel::exportFailed, this, [this](const QString &err) {
        m_platform->servicesFor(currentToolId()).showStatus(
            StatusState::Error, QStringLiteral("日志导出失败：%1").arg(err));
    });
    m_log->setTitleResolver([this](const QString &toolId) {
        const int index = m_registry.indexOf(toolId);
        return index >= 0 ? m_registry.infoAt(index).title : toolId;
    });
}

void MainWindow::installShortcuts()
{
    auto add = [this](const QKeySequence &keys, std::function<void()> action) {
        auto *shortcut = new QShortcut(keys, this);
        shortcut->setContext(Qt::WindowShortcut);
        connect(shortcut, &QShortcut::activated, this, std::move(action));
    };

    for (int i = 0; i < 9; ++i)
        add(QKeySequence(Qt::CTRL + Qt::Key_1 + i), [this, i] { selectTool(i); });
    add(QKeySequence(Qt::CTRL + Qt::Key_0), [this] { showToolHub(!isToolHubVisible()); });
    add(QKeySequence(Qt::CTRL + Qt::Key_B), [this] { setSidebarCollapsed(!isSidebarCollapsed()); });
    add(QKeySequence(Qt::CTRL + Qt::Key_J), [this] { setAiCopilotVisible(!isAiCopilotVisible()); });
    add(QKeySequence(Qt::CTRL + Qt::Key_Backslash), [this] {
        executeGlobalCommand(QStringLiteral("toggle-split"));
    });
    add(QKeySequence(Qt::CTRL + Qt::SHIFT + Qt::Key_T), [this] {
        executeGlobalCommand(QStringLiteral("toggle-theme"));
    });
    add(QKeySequence(Qt::CTRL + Qt::Key_K), [this] { openQuickLauncher(); });
    add(QKeySequence(Qt::ALT + Qt::Key_Up), [this] { stepTool(-1); });
    add(QKeySequence(Qt::ALT + Qt::Key_Down), [this] { stepTool(+1); });
    add(QKeySequence(Qt::CTRL + Qt::Key_PageUp), [this] { stepPage(-1); });
    add(QKeySequence(Qt::CTRL + Qt::Key_PageDown), [this] { stepPage(+1); });
    add(QKeySequence(Qt::CTRL + Qt::Key_L), [this] { setLogPanelVisible(!isLogPanelVisible()); });
    add(QKeySequence(Qt::Key_F6), [this] { cycleFocus(); });
    add(QKeySequence(Qt::Key_F1), [this] { showShortcutHelp(); });
}

QString MainWindow::shortcutHelpText()
{
    return QStringLiteral(
        "<table cellspacing='6' cellpadding='2'>"
        "<tr><td><b>Ctrl+0</b></td><td>打开 / 返回工具中心（按分类浏览全部模块）</td></tr>"
        "<tr><td><b>Ctrl+B</b></td><td>展开 / 折叠左侧工具导航栏</td></tr>"
        "<tr><td><b>Ctrl+J</b></td><td>开启 / 收起 AI 智能运维副驾侧边栏</td></tr>"
        "<tr><td><b>Ctrl+\\</b></td><td>开启 / 关闭左右双栏分屏对照</td></tr>"
        "<tr><td><b>Ctrl+Shift+T</b></td><td>切换浅色工业风 / 深色护眼主题</td></tr>"
        "<tr><td><b>Ctrl+K</b></td><td>全局命令面板（搜工具/拼音首字母/分屏/主题与密度）</td></tr>"
        "<tr><td><b>Ctrl+1 … Ctrl+9</b></td><td>切换到第 N 个工具模块</td></tr>"
        "<tr><td><b>Alt+↑ / Alt+↓</b></td><td>上一个 / 下一个工具模块</td></tr>"
        "<tr><td><b>Ctrl+PageUp / PageDown</b></td><td>当前工具的上一页 / 下一页</td></tr>"
        "<tr><td><b>F6</b></td><td>在顶部工具带、页面条、工作区、日志框之间移动焦点</td></tr>"
        "<tr><td><b>Ctrl+L</b></td><td>显示 / 隐藏底部消息日志</td></tr>"
        "<tr><td><b>← → / ↑ ↓</b></td><td>工具带或页面条内逐项移动</td></tr>"
        "<tr><td><b>右键工具/标签</b></td><td>在右侧分屏打开、置顶到常用或关闭标签</td></tr>"
        "<tr><td><b>F1</b></td><td>显示本帮助</td></tr>"
        "</table>"
        "<p style='margin-top:8px;color:#596370;'>单个工具后台执行任务时，左侧栏与标签会显示运行中徽章，您仍可自由切换到其他工具继续工作。</p>");
}

void MainWindow::showShortcutHelp()
{
    QMessageBox box(QMessageBox::Information, QStringLiteral("操作帮助"),
                    shortcutHelpText(), QMessageBox::Ok, this);
    box.setTextFormat(Qt::RichText);
    box.exec();
}

int MainWindow::toolCount() const
{
    return m_host ? m_host->count() : 0;
}

int MainWindow::currentToolIndex() const
{
    return m_host ? m_host->currentIndex() : -1;
}

QString MainWindow::currentToolId() const
{
    const int index = currentToolIndex();
    return index >= 0 ? m_host->info(index).id : QString();
}

ToolView *MainWindow::currentView() const
{
    return m_host ? m_host->view(currentToolIndex()) : nullptr;
}

bool MainWindow::navigationLocked() const
{
    return m_platform->gate()->isLocked();
}

bool MainWindow::isToolBusy(const QString &toolId) const
{
    return m_platform && m_platform->gate()->isToolBusy(toolId);
}

bool MainWindow::selectTool(int index)
{
    if (!m_host || index < 0 || index >= m_host->count())
        return false;
    showToolHub(false);
    if (index == m_splitToolIndex) {
        swapSplitPanes();
        return true;
    }
    if (index != m_host->currentIndex())
        m_host->activate(index);
    if (!m_openToolIndices.contains(index))
        m_openToolIndices.append(index);
    recordRecentTool(m_host->info(index).id);
    syncRailSelection();
    syncOpenToolTabs();
    refreshChrome();
    return true;
}

bool MainWindow::selectToolById(const QString &toolId)
{
    const int index = m_registry.indexOf(toolId);
    return index >= 0 && selectTool(index);
}

bool MainWindow::stepTool(int delta)
{
    const int target = currentToolIndex() + delta;
    if (delta == 0 || target < 0 || target >= toolCount())
        return false;
    return selectTool(target);
}

bool MainWindow::selectPage(int index)
{
    ToolView *view = currentView();
    if (!view || isToolBusy(currentToolId()))
        return false;
    return view->setCurrentPage(index);
}

bool MainWindow::selectPageById(const QString &pageId)
{
    ToolView *view = currentView();
    if (!view)
        return false;
    return selectPage(view->indexOfPage(pageId));
}

bool MainWindow::stepPage(int delta)
{
    ToolView *view = currentView();
    if (!view || isToolBusy(currentToolId()))
        return false;
    return view->stepPage(delta);
}

void MainWindow::onRailRowChanged(int row)
{
    if (m_syncingRail || row < 0)
        return;
    if (!selectTool(row))
        syncRailSelection();
}

void MainWindow::syncRailSelection()
{
    const int index = currentToolIndex();
    if (index < 0)
        return;
    if (m_rail->currentRow() != index) {
        m_syncingRail = true;
        m_rail->setCurrentRow(index);
        m_syncingRail = false;
    }
    if (QListWidgetItem *it = m_rail->item(index))
        m_rail->scrollToItem(it, QAbstractItemView::EnsureVisible);
}

void MainWindow::setSidebarCollapsed(bool collapsed)
{
    if (!m_sidebar || !m_rail)
        return;
    const int targetWidth = collapsed ? ToolRail::kCollapsedWidth : ToolRail::kExpandedWidth;
    const int startWidth = m_sidebar->width();
    m_rail->setCollapsed(collapsed);
    if (m_sidebarFilterBar)
        m_sidebarFilterBar->setVisible(!collapsed);
    if (m_hubBtn) {
        m_hubBtn->setToolButtonStyle(collapsed ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
        m_hubBtn->setText(collapsed ? QString() : QStringLiteral(" 工具中心 (Ctrl+0)"));
    }

    if (isVisible() && startWidth > 0 && startWidth != targetWidth) {
        auto *anim = new QVariantAnimation(m_sidebar);
        anim->setDuration(150);
        anim->setStartValue(startWidth);
        anim->setEndValue(targetWidth);
        anim->setEasingCurve(QEasingCurve::OutCubic);
        QPointer<QFrame> guard(m_sidebar);
        connect(anim, &QVariantAnimation::valueChanged, m_sidebar, [guard](const QVariant &v) {
            if (guard)
                guard->setFixedWidth(v.toInt());
        });
        anim->start(QAbstractAnimation::DeleteWhenStopped);
    } else {
        m_sidebar->setFixedWidth(targetWidth);
    }
}

bool MainWindow::isSidebarCollapsed() const
{
    return m_rail && m_rail->isCollapsed();
}

int MainWindow::openToolTabCount() const
{
    return m_openToolIndices.size();
}

void MainWindow::closeToolTab(int tabIndex)
{
    if (tabIndex < 0 || tabIndex >= m_openToolIndices.size())
        return;
    const int targetTool = m_openToolIndices.at(tabIndex);
    if (targetTool >= 0 && targetTool < m_host->count()) {
        const ToolInfo info = m_host->info(targetTool);
        if (isToolBusy(info.id)) {
            ui::showToast(this, ui::ToastTone::Warning,
                          QStringLiteral("“%1”正在执行后台任务，暂时无法关闭标签").arg(info.title),
                          2200);
            return;
        }
    }
    // 至少保留 1 个打开的标签；若仅剩 1 个则切换到工具中心
    if (m_openToolIndices.size() <= 1) {
        showToolHub(true);
        return;
    }
    const int removedTool = m_openToolIndices.takeAt(tabIndex);
    if (removedTool == m_splitToolIndex)
        closeSplitView();
    if (removedTool == currentToolIndex()) {
        const int nextTab = qBound(0, tabIndex - 1, m_openToolIndices.size() - 1);
        selectTool(m_openToolIndices.at(nextTab));
    } else {
        syncOpenToolTabs();
    }
}

void MainWindow::syncOpenToolTabs()
{
    if (!m_openTabs || !m_host)
        return;
    const Theme &theme = Theme::workbench();
    NavigationGate *gate = m_platform->gate();
    m_syncingTabs = true;
    while (m_openTabs->count() > 0)
        m_openTabs->removeTab(0);

    int activeTab = -1;
    const int cur = currentToolIndex();
    for (int i = 0; i < m_openToolIndices.size(); ++i) {
        const int toolIdx = m_openToolIndices.at(i);
        if (toolIdx < 0 || toolIdx >= m_host->count())
            continue;
        const ToolInfo info = m_host->info(toolIdx);
        const bool avail = m_host->state(toolIdx) != ToolHost::State::Failed;
        const bool busy = gate->isToolBusy(info.id);
        const QString title = busy ? QStringLiteral("● %1").arg(info.title) : info.title;
        const int t = m_openTabs->addTab(
            avail ? IconFactory::icon(info.iconKey, busy ? theme.logWarning : theme.primary,
                                      busy ? theme.logWarning : theme.primary,
                                      theme.disabledText, theme.accent)
                  : IconFactory::icon(info.iconKey, theme.disabledText, theme.disabledText,
                                      theme.disabledText, theme.disabledText),
            title);
        QString tip = QStringLiteral("[%1] %2").arg(info.effectiveCategory(), info.summary);
        if (busy) {
            const QString r = gate->toolBusyReason(info.id);
            tip += QStringLiteral("\n● 运行中：%1").arg(r.isEmpty() ? QStringLiteral("后台任务执行中") : r);
        }
        m_openTabs->setTabToolTip(t, tip);
        if (toolIdx == cur)
            activeTab = t;
    }
    if (activeTab >= 0)
        m_openTabs->setCurrentIndex(activeTab);
    m_syncingTabs = false;
}

bool MainWindow::isSplitViewActive() const
{
    return m_splitToolIndex >= 0 && m_splitPane && !m_splitPane->isHidden();
}

QString MainWindow::splitToolId() const
{
    if (m_splitToolIndex < 0 || !m_host || m_splitToolIndex >= m_host->count())
        return {};
    return m_host->info(m_splitToolIndex).id;
}

int MainWindow::pickDefaultSplitToolIndex() const
{
    if (!m_host || m_host->count() < 2)
        return -1;
    const int cur = currentToolIndex();
    const int compareIdx = m_registry.indexOf(QStringLiteral("compare"));
    if (compareIdx >= 0 && compareIdx != cur && m_host->state(compareIdx) == ToolHost::State::Ready)
        return compareIdx;
    for (int i = 0; i < m_host->count(); ++i) {
        if (i != cur && m_host->state(i) == ToolHost::State::Ready)
            return i;
    }
    for (int i = 0; i < m_host->count(); ++i) {
        if (i != cur)
            return i;
    }
    return -1;
}

void MainWindow::syncSplitCombo()
{
    if (!m_splitToolCombo || !m_host)
        return;
    m_syncingSplitCombo = true;
    m_splitToolCombo->clear();
    int matchIdx = -1;
    for (int i = 0; i < m_host->count(); ++i) {
        const ToolInfo info = m_host->info(i);
        m_splitToolCombo->addItem(info.title, i);
        if (i == m_splitToolIndex)
            matchIdx = i;
    }
    if (matchIdx >= 0)
        m_splitToolCombo->setCurrentIndex(matchIdx);
    m_syncingSplitCombo = false;
}

bool MainWindow::openSplitTool(int index)
{
    if (!m_host || !m_splitPane || !m_splitContentLayout || index < 0 || index >= m_host->count())
        return false;
    if (index == currentToolIndex()) {
        ui::showToast(this, ui::ToastTone::Info, QStringLiteral("该工具已在左侧主视图打开，请选择其他工具分屏对照"), 2000);
        return false;
    }

    showToolHub(false);

    if (m_splitToolIndex == index && isSplitViewActive())
        return true;

    // 归还原右侧分屏工具回 m_stack
    if (m_splitWidget) {
        m_splitContentLayout->removeWidget(m_splitWidget);
        m_stack->addWidget(m_splitWidget);
        m_splitWidget.clear();
    }
    if (m_splitToolIndex >= 0 && m_splitToolIndex != currentToolIndex())
        m_host->deactivateSecondary(m_splitToolIndex);

    QWidget *w = m_host->ensureWidget(index);
    if (!w) {
        m_splitToolIndex = -1;
        m_splitPane->hide();
        return false;
    }

    m_stack->removeWidget(w);
    m_splitContentLayout->addWidget(w);
    w->show();
    m_splitWidget = w;
    m_splitToolIndex = index;
    m_host->activateSecondary(index);

    const bool wasHidden = m_splitPane->isHidden();
    if (isAiCopilotVisible() && !isSidebarCollapsed() && width() < 1260)
        setSidebarCollapsed(true);
    m_splitPane->show();
    if (wasHidden && m_workSplitter) {
        const int sideW = m_sidebar ? m_sidebar->width() : 0;
        const int aiW = isAiCopilotVisible() ? qMax(m_aiCopilot->width(), 350) : 0;
        const int totalW = qMax(width() - sideW - aiW, 560);
        m_workSplitter->setSizes({totalW / 2, totalW / 2});
    }
    if (m_topSplitBtn) {
        const QSignalBlocker blocker(m_topSplitBtn);
        m_topSplitBtn->setChecked(true);
    }
    if (!m_openToolIndices.contains(index))
        m_openToolIndices.append(index);
    syncOpenToolTabs();
    syncSplitCombo();
    return true;
}

bool MainWindow::openSplitToolById(const QString &toolId)
{
    const int idx = m_registry.indexOf(toolId);
    return idx >= 0 && openSplitTool(idx);
}

void MainWindow::closeSplitView()
{
    if (m_splitWidget) {
        if (m_splitContentLayout)
            m_splitContentLayout->removeWidget(m_splitWidget);
        if (m_stack)
            m_stack->addWidget(m_splitWidget);
        m_splitWidget.clear();
    }
    if (m_splitToolIndex >= 0 && m_host && m_splitToolIndex != currentToolIndex())
        m_host->deactivateSecondary(m_splitToolIndex);
    m_splitToolIndex = -1;
    if (m_splitPane)
        m_splitPane->hide();
    if (m_topSplitBtn) {
        const QSignalBlocker blocker(m_topSplitBtn);
        m_topSplitBtn->setChecked(false);
    }
}

void MainWindow::swapSplitPanes()
{
    if (!isSplitViewActive() || !m_host)
        return;
    const int oldLeft = currentToolIndex();
    const int oldRight = m_splitToolIndex;
    if (oldLeft < 0 || oldRight < 0 || oldLeft == oldRight)
        return;

    // 先将右侧工具放回 m_stack，切换左侧为 oldRight，再将 oldLeft 放到右侧
    if (m_splitWidget) {
        m_splitContentLayout->removeWidget(m_splitWidget);
        m_stack->addWidget(m_splitWidget);
        m_splitWidget.clear();
    }
    m_splitToolIndex = -1;

    m_host->activate(oldRight);
    if (!m_openToolIndices.contains(oldRight))
        m_openToolIndices.append(oldRight);
    recordRecentTool(m_host->info(oldRight).id);
    syncRailSelection();
    syncOpenToolTabs();
    refreshChrome();

    openSplitTool(oldLeft);
}

void MainWindow::handleToolIntent(const ToolIntent &intent)
{
    if (m_tornDown || !m_host || intent.targetToolId.isEmpty())
        return;

    // 平台级 AI 运维副驾意图拦截（从首页极光指令栏或任意工具一键唤起 AI 副驾）
    if (intent.targetToolId == QLatin1String("ai-copilot")) {
        setAiCopilotVisible(true);
        const QString prompt = intent.payload.value(QStringLiteral("prompt")).toString();
        if (!prompt.isEmpty() && m_aiCopilot)
            m_aiCopilot->submitPrompt(prompt);
        return;
    }

    const int targetIdx = m_registry.indexOf(intent.targetToolId);
    if (targetIdx < 0) {
        m_platform->servicesFor(intent.fromToolId).logWarning(
            QStringLiteral("跨工具意图目标不存在：%1 (%2)").arg(intent.targetToolId, intent.action));
        return;
    }

    if (intent.openInSplit && targetIdx != currentToolIndex()) {
        if (!openSplitTool(targetIdx))
            selectTool(targetIdx);
    } else {
        selectTool(targetIdx);
    }

    const bool handled = m_host->dispatchIntent(targetIdx, intent);
    if (handled) {
        const QString title = m_host->info(targetIdx).title;
        ui::showToast(this, ui::ToastTone::Success,
                      intent.openInSplit
                          ? QStringLiteral("已在右侧分屏打开「%1」并载入数据").arg(title)
                          : QStringLiteral("已将数据发送至「%1」").arg(title),
                      2400);
    }
}

void MainWindow::recordRecentTool(const QString &toolId)
{
    if (toolId.isEmpty())
        return;
    m_recentToolIds.removeAll(toolId);
    m_recentToolIds.prepend(toolId);
    while (m_recentToolIds.size() > 8)
        m_recentToolIds.removeLast();
    if (m_rail)
        m_rail->setRecentToolIds(m_recentToolIds);
}

void MainWindow::onViewCreated(int index)
{
    ToolView *view = m_host->view(index);
    if (!view)
        return;
    const QString toolId = m_host->info(index).id;
    const QString savedPage = m_savedToolPages.value(toolId);
    if (!savedPage.isEmpty()) {
        const int pageIdx = view->indexOfPage(savedPage);
        if (pageIdx >= 0)
            view->setCurrentPage(pageIdx);
    }
    connect(view, &ToolView::currentPageChanged, this, [this, view, toolId] {
        const int p = view->currentPage();
        if (p >= 0)
            m_savedToolPages.insert(toolId, view->pageInfo(p).id);
        if (view == currentView())
            refreshChrome();
    });
    view->setNavigationEnabled(!isToolBusy(toolId));
}

void MainWindow::refreshChrome()
{
    const int index = currentToolIndex();
    const QString host = QSysInfo::machineHostName();
    const QString hostSuffix = host.isEmpty() ? QString() : QStringLiteral("@%1").arg(host);

    if (index < 0) {
        m_crumbTool->setText(QStringLiteral("无工具"));
        m_crumbPage->clear();
        setWindowTitle(AppInfo::productName() + hostSuffix);
        refreshStatus();
        return;
    }

    const ToolInfo info = m_host->info(index);
    QString pageTitle;
    if (ToolView *view = currentView())
        pageTitle = view->pageInfo(view->currentPage()).title;

    m_crumbTool->setText(info.title);
    m_crumbPage->setText(pageTitle);

    // 标题栏贴合参考图风格：滕王阁@主机名 — 工具名 · 页面名
    setWindowTitle((pageTitle.isEmpty() || pageTitle == info.title)
                       ? QStringLiteral("%1%2 — %3").arg(AppInfo::productName(), hostSuffix, info.title)
                       : QStringLiteral("%1%2 — %3 · %4")
                             .arg(AppInfo::productName(), hostSuffix, info.title, pageTitle));

    m_log->setCurrentTool(info.id, info.title);
    if (m_aiCopilot)
        m_aiCopilot->setActiveToolContext(info.id, info.title);
    refreshStatus();
}

void MainWindow::refreshStatus()
{
    const int index = currentToolIndex();
    if (index >= 0 && m_host->state(index) == ToolHost::State::Failed) {
        m_status->setStatus({StatusState::Error,
                             QStringLiteral("“%1”不可用：%2")
                                 .arg(m_host->info(index).title, m_host->error(index))});
        return;
    }
    m_status->setStatus(m_platform->status()->current(currentToolId()));
}

void MainWindow::refreshNavigationLock()
{
    if (m_tornDown)
        return;
    NavigationGate *gate = m_platform->gate();

    // Wave 2：解除全局导航冻结，升级为“单工具运行态徽章”：
    // 单个工具后台执行期间，侧边栏、多标签条、工具中心与 Ctrl+K 均保持自由可用，
    // 仅锁定正在执行任务的工具自身页面条，并在侧栏/标签/状态栏显示运行中徽章。
    for (int i = 0; i < toolCount(); ++i) {
        const QString toolId = m_host->info(i).id;
        const bool toolBusy = gate->isToolBusy(toolId);
        if (m_rail)
            m_rail->setToolBusy(i, toolBusy, gate->toolBusyReason(toolId));
        if (ToolView *view = m_host->view(i))
            view->setNavigationEnabled(!toolBusy);
    }
    syncOpenToolTabs();
    m_status->setLocks(gate->activeHolds());
}

void MainWindow::cycleFocus()
{
    QVector<QWidget *> zones;
    auto addZone = [this, &zones](QWidget *w) {
        if (w && w->isEnabled() && w->isVisibleTo(this))
            zones.append(w);
    };

    addZone(m_rail);
    if (ToolView *view = currentView()) {
        addZone(view->tabBar());
        addZone(firstFocusable(view->pageWidget(view->currentPage())));
    } else {
        addZone(firstFocusable(m_stack->currentWidget()));
    }
    if (isSplitViewActive() && m_splitWidget)
        addZone(firstFocusable(m_splitWidget));
    if (isAiCopilotVisible() && m_aiCopilot)
        addZone(firstFocusable(m_aiCopilot));
    if (m_log->isVisibleTo(this))
        addZone(m_log->view());
    addZone(m_status->logToggle());

    if (zones.isEmpty())
        return;

    ToolView *view = currentView();
    QWidget *pageRoot = view ? view->pageWidget(view->currentPage()) : m_stack->currentWidget();
    QWidget *focused = QApplication::focusWidget();
    int current = -1;
    for (int i = 0; i < zones.size() && focused; ++i) {
        QWidget *zone = zones.at(i);
        const bool isPageZone = pageRoot && pageRoot->isAncestorOf(zone);
        const bool isSplitZone = m_splitWidget && m_splitWidget->isAncestorOf(zone);
        const bool isAiZone = m_aiCopilot && m_aiCopilot->isAncestorOf(zone);
        const bool inside = focused == zone
            || (isPageZone ? (pageRoot->isAncestorOf(focused) || focused == pageRoot)
            : isSplitZone ? (m_splitWidget->isAncestorOf(focused) || focused == m_splitWidget)
            : isAiZone ? (m_aiCopilot->isAncestorOf(focused) || focused == m_aiCopilot)
                       : zone->isAncestorOf(focused));
        if (inside) {
            current = i;
            break;
        }
    }
    zones.at((current + 1) % zones.size())->setFocus(Qt::TabFocusReason);
}

void MainWindow::setLogPanelVisible(bool visible)
{
    if (isLogPanelVisible() != visible) {
        if (visible) {
            m_log->show();
            const int total = m_splitter->height();
            if (total > 0) {
                const int fallback = qBound(96, total * 18 / 100, 128);
                const int logHeight = m_preferredLogHeight > 0
                    ? qBound(80, m_preferredLogHeight, qMax(100, total - 200))
                    : fallback;
                m_splitter->setSizes({qMax(200, total - logHeight), logHeight});
            }
        } else {
            const QList<int> sizes = m_splitter->sizes();
            if (sizes.size() >= 2 && sizes.at(1) >= 70)
                m_preferredLogHeight = sizes.at(1);
            m_log->hide();
        }
    }
    QPushButton *toggle = m_status->logToggle();
    if (toggle->isChecked() != visible) {
        const bool blocked = toggle->blockSignals(true);
        toggle->setChecked(visible);
        toggle->blockSignals(blocked);
    }
    if (m_topLogBtn && m_topLogBtn->isChecked() != visible) {
        const bool blocked = m_topLogBtn->blockSignals(true);
        m_topLogBtn->setChecked(visible);
        m_topLogBtn->blockSignals(blocked);
    }
}

bool MainWindow::isLogPanelVisible() const
{
    return !m_log->isHidden();
}

void MainWindow::showToolHub(bool visible)
{
    if (!m_bodyStack || !m_hubView)
        return;
    m_bodyStack->setCurrentWidget(visible ? static_cast<QWidget *>(m_hubView)
                                          : static_cast<QWidget *>(m_workSplitter));
    if (m_hubBtn) {
        const QSignalBlocker blocker(m_hubBtn);
        m_hubBtn->setChecked(visible);
    }
    if (visible)
        m_hubView->focusSearch();
}

bool MainWindow::isToolHubVisible() const
{
    return m_bodyStack && m_bodyStack->currentWidget() == m_hubView;
}

void MainWindow::refreshActionIcons()
{
    const Theme &theme = Theme::workbench();
    auto setBtnIcon = [&](QAbstractButton *btn, const QString &key) {
        if (btn)
            btn->setIcon(IconFactory::icon(key, theme.primary, theme.primary,
                                           theme.disabledText, theme.accent));
    };
    setBtnIcon(m_quickSearchBtn, QStringLiteral("search"));
    setBtnIcon(m_topSplitBtn, QStringLiteral("compare"));
    setBtnIcon(m_topThemeBtn, QStringLiteral("overview"));
    setBtnIcon(m_topLogBtn, QStringLiteral("log"));
    setBtnIcon(m_topHelpBtn, QStringLiteral("help"));
    setBtnIcon(m_topExitBtn, QStringLiteral("exit"));
    setBtnIcon(m_hubBtn, QStringLiteral("hub"));
    if (m_topAiBtn) {
        m_topAiBtn->setIcon(IconFactory::icon(QStringLiteral("ai"), QColor(0xff, 0xff, 0xff),
                                              QColor(0xff, 0xff, 0xff), theme.disabledText,
                                              QColor(0x38, 0xbd, 0xf8)));
    }
}

void MainWindow::setAppearance(ThemeMode mode, UiDensity density)
{
    m_themeMode = mode;
    m_uiDensity = density;
    Theme::setActive(mode, density);
    const Theme &theme = Theme::workbench();
    if (qApp)
        qApp->setPalette(theme.palette());
    setPalette(theme.palette());
    setStyleSheet(theme.styleSheet());
    update();

    if (m_topThemeBtn) {
        const QSignalBlocker blocker(m_topThemeBtn);
        m_topThemeBtn->setChecked(mode == ThemeMode::Dark);
        m_topThemeBtn->setText(mode == ThemeMode::Dark ? QStringLiteral("浅色") : QStringLiteral("深色"));
    }
    refreshActionIcons();
    if (m_rail)
        m_rail->viewport()->update();
    if (m_log)
        m_log->refreshTheme();
    if (m_hubView)
        m_hubView->refreshTheme();
    if (m_host)
        m_host->notifyThemeChanged();
    if (m_aiCopilot)
        m_aiCopilot->refreshTheme();
    syncOpenToolTabs();
    refreshStatus();
}

void MainWindow::setAiCopilotVisible(bool visible)
{
    if (!m_aiCopilot)
        return;
    const bool wasHidden = m_aiCopilot->isHidden();
    if (visible && isSplitViewActive() && !isSidebarCollapsed() && width() < 1260)
        setSidebarCollapsed(true);
    m_aiCopilot->setVisible(visible);
    if (visible && wasHidden && m_aiSplitter) {
        const int totalW = qMax(m_aiSplitter->width(), width() - (m_sidebar ? m_sidebar->width() : 0));
        const int aiW = qBound(320, totalW * 32 / 100, 380);
        m_aiSplitter->setSizes({qMax(420, totalW - aiW), aiW});
    }
    if (m_topAiBtn) {
        const QSignalBlocker blocker(m_topAiBtn);
        m_topAiBtn->setChecked(visible);
    }
}

bool MainWindow::isAiCopilotVisible() const
{
    return m_aiCopilot && !m_aiCopilot->isHidden();
}

bool MainWindow::executeGlobalCommand(const QString &commandId)
{
    if (commandId == QLatin1String("toggle-theme")) {
        const ThemeMode next = (m_themeMode == ThemeMode::Dark) ? ThemeMode::Light : ThemeMode::Dark;
        setAppearance(next, m_uiDensity);
        ui::showToast(this, ui::ToastTone::Info,
                      next == ThemeMode::Dark ? QStringLiteral("已切换至深色护眼主题")
                                              : QStringLiteral("已切换至经典浅色主题"),
                      2000);
        return true;
    }
    if (commandId == QLatin1String("toggle-density")) {
        const UiDensity next = (m_uiDensity == UiDensity::Compact) ? UiDensity::Standard : UiDensity::Compact;
        setAppearance(m_themeMode, next);
        ui::showToast(this, ui::ToastTone::Info,
                      next == UiDensity::Compact ? QStringLiteral("已切换至紧凑界面密度（适配 1366×768 屏）")
                                                 : QStringLiteral("已切换至标准界面密度"),
                      2000);
        return true;
    }
    if (commandId == QLatin1String("toggle-ai")) {
        setAiCopilotVisible(!isAiCopilotVisible());
        return true;
    }
    if (commandId == QLatin1String("toggle-split")) {
        if (isSplitViewActive()) {
            closeSplitView();
        } else {
            const int target = pickDefaultSplitToolIndex();
            if (target >= 0)
                openSplitTool(target);
            else
                ui::showToast(this, ui::ToastTone::Info, QStringLiteral("当前仅有一个工具模块，无法开启分屏"), 2000);
        }
        return true;
    }
    if (commandId == QLatin1String("swap-split")) {
        swapSplitPanes();
        return true;
    }
    if (commandId == QLatin1String("toggle-sidebar")) {
        setSidebarCollapsed(!isSidebarCollapsed());
        return true;
    }
    if (commandId == QLatin1String("toggle-log")) {
        setLogPanelVisible(!isLogPanelVisible());
        return true;
    }
    if (commandId == QLatin1String("open-hub")) {
        showToolHub(!isToolHubVisible());
        return true;
    }
    if (commandId == QLatin1String("clear-log")) {
        m_platform->log()->clear();
        ui::showToast(this, ui::ToastTone::Success, QStringLiteral("已清空全部消息日志"), 1800);
        return true;
    }
    return false;
}

void MainWindow::openQuickLauncher()
{
    if (!m_host || m_host->count() == 0)
        return;
    QVector<ToolInfo> infos;
    QVector<bool> avail;
    infos.reserve(m_host->count());
    avail.reserve(m_host->count());
    for (int i = 0; i < m_host->count(); ++i) {
        infos.append(m_host->info(i));
        avail.append(m_host->state(i) != ToolHost::State::Failed);
    }

    QVector<QuickLauncherDialog::CommandItem> commands;
    commands.append({QStringLiteral("toggle-theme"),
                     m_themeMode == ThemeMode::Dark ? QStringLiteral("切换至经典浅色主题")
                                                    : QStringLiteral("切换至深色护眼主题"),
                     QStringLiteral("实时切换浅色工业风与深色护眼模式"),
                     QStringLiteral("overview"),
                     QStringList{QStringLiteral("dark"), QStringLiteral("light"), QStringLiteral("theme"),
                                 QStringLiteral("深色"), QStringLiteral("浅色"), QStringLiteral("主题"),
                                 QStringLiteral("ss"), QStringLiteral("zt")},
                     QStringLiteral("Ctrl+Shift+T")});
    commands.append({QStringLiteral("toggle-density"),
                     m_uiDensity == UiDensity::Compact ? QStringLiteral("切换至标准界面密度")
                                                       : QStringLiteral("切换至紧凑界面密度"),
                     QStringLiteral("调整行高与内边距，适配工控小屏或高分大屏"),
                     QStringLiteral("environment"),
                     QStringList{QStringLiteral("compact"), QStringLiteral("standard"), QStringLiteral("density"),
                                 QStringLiteral("紧凑"), QStringLiteral("标准"), QStringLiteral("密度"),
                                 QStringLiteral("jc"), QStringLiteral("md")},
                     QString()});
    commands.append({QStringLiteral("toggle-ai"),
                     isAiCopilotVisible() ? QStringLiteral("收起 AI 智能运维副驾")
                                          : QStringLiteral("唤起 AI 智能运维副驾"),
                     QStringLiteral("自然语言生成运维脚本、实时态势诊断与一键注入自定义脚本"),
                     QStringLiteral("ai"),
                     QStringList{QStringLiteral("ai"), QStringLiteral("copilot"), QStringLiteral("llm"),
                                 QStringLiteral("助手"), QStringLiteral("副驾"), QStringLiteral("智能")},
                     QStringLiteral("Ctrl+J")});
    commands.append({QStringLiteral("toggle-split"),
                     isSplitViewActive() ? QStringLiteral("关闭左右分屏对照")
                                         : QStringLiteral("开启左右双栏分屏对照"),
                     QStringLiteral("并排同时操作两个工具模块（例如部署/筛选 + 文件对比）"),
                     QStringLiteral("compare"),
                     QStringList{QStringLiteral("split"), QStringLiteral("分屏"), QStringLiteral("双栏"),
                                 QStringLiteral("fp"), QStringLiteral("sl")},
                     QStringLiteral("Ctrl+\\")});
    if (isSplitViewActive()) {
        commands.append({QStringLiteral("swap-split"),
                         QStringLiteral("交换左右分屏工具"),
                         QStringLiteral("将当前左侧主工具与右侧分屏工具互换位置"),
                         QStringLiteral("compare"),
                         QStringList{QStringLiteral("swap"), QStringLiteral("交换"), QStringLiteral("jh")},
                         QString()});
    }
    commands.append({QStringLiteral("toggle-sidebar"),
                     isSidebarCollapsed() ? QStringLiteral("展开左侧导航栏")
                                          : QStringLiteral("折叠左侧导航栏"),
                     QStringLiteral("切换 188px 展开态与 52px 极窄图标栏"),
                     QStringLiteral("hub"),
                     QStringList{QStringLiteral("sidebar"), QStringLiteral("collapse"),
                                 QStringLiteral("侧栏"), QStringLiteral("折叠"), QStringLiteral("cl")},
                     QStringLiteral("Ctrl+B")});
    commands.append({QStringLiteral("toggle-log"),
                     isLogPanelVisible() ? QStringLiteral("隐藏底部消息日志")
                                         : QStringLiteral("显示底部消息日志"),
                     QStringLiteral("展开或收起底部消息日志框"),
                     QStringLiteral("log"),
                     QStringList{QStringLiteral("log"), QStringLiteral("日志"), QStringLiteral("rz")},
                     QStringLiteral("Ctrl+L")});
    commands.append({QStringLiteral("open-hub"),
                     QStringLiteral("打开工具中心"),
                     QStringLiteral("按分类卡片浏览全部工具模块"),
                     QStringLiteral("hub"),
                     QStringList{QStringLiteral("hub"), QStringLiteral("中心"), QStringLiteral("gjzx")},
                     QStringLiteral("Ctrl+0")});
    commands.append({QStringLiteral("clear-log"),
                     QStringLiteral("清空消息日志"),
                     QStringLiteral("清除当前内存中的消息日志记录"),
                     QStringLiteral("log"),
                     QStringList{QStringLiteral("clear"), QStringLiteral("清空"), QStringLiteral("qkrz")},
                     QString()});

    QuickLauncherDialog dlg(this);
    dlg.setTools(infos, avail);
    dlg.setCommands(commands);
    if (dlg.exec() == QDialog::Accepted) {
        if (!dlg.selectedCommandId().isEmpty())
            executeGlobalCommand(dlg.selectedCommandId());
        else if (dlg.selectedToolIndex() >= 0)
            selectTool(dlg.selectedToolIndex());
    }
}

void MainWindow::showMoreToolsMenu()
{
    if (!m_host || m_host->count() == 0)
        return;
    const Theme &theme = Theme::workbench();
    QMenu menu(this);
    QMap<QString, QMenu *> catMenus;
    QStringList catOrder;
    for (int i = 0; i < m_host->count(); ++i) {
        const QString cat = m_host->info(i).effectiveCategory();
        if (!catOrder.contains(cat))
            catOrder.append(cat);
    }
    for (const QString &cat : catOrder)
        catMenus.insert(cat, menu.addMenu(cat));

    for (int i = 0; i < m_host->count(); ++i) {
        const ToolInfo info = m_host->info(i);
        const bool ok = (m_host->state(i) != ToolHost::State::Failed);
        QMenu *sub = catMenus.value(info.effectiveCategory());
        QAction *act = sub->addAction(
            ok ? IconFactory::icon(info.iconKey, theme.primary, theme.primary, theme.disabledText, theme.accent)
               : IconFactory::icon(info.iconKey, theme.disabledText, theme.disabledText, theme.disabledText, theme.disabledText),
            ok ? info.title : QStringLiteral("%1（不可用）").arg(info.title));
        act->setCheckable(true);
        act->setChecked(i == currentToolIndex() && !isToolHubVisible());
        connect(act, &QAction::triggered, this, [this, i]() { selectTool(i); });
    }
    menu.addSeparator();
    QAction *openHub = menu.addAction(QStringLiteral("打开工具中心 (Ctrl+0)"));
    connect(openHub, &QAction::triggered, this, [this]() { showToolHub(true); });
    menu.exec(m_moreToolsBtn->mapToGlobal(QPoint(0, m_moreToolsBtn->height())));
}

SessionState MainWindow::captureSessionState() const
{
    SessionState state;
    state.windowSize = size();
    state.logVisible = isLogPanelVisible();
    if (isLogPanelVisible()) {
        const QList<int> sizes = m_splitter->sizes();
        if (sizes.size() >= 2 && sizes.at(1) > 0)
            state.logHeight = sizes.at(1);
    } else if (m_preferredLogHeight > 0) {
        state.logHeight = m_preferredLogHeight;
    }

    state.sidebarCollapsed = isSidebarCollapsed();
    state.hasPinnedOverride = m_hasPinnedOverride;
    if (m_rail)
        state.pinnedToolIds = m_rail->pinnedToolIds();
    state.recentToolIds = m_recentToolIds;
    state.themeMode = (m_themeMode == ThemeMode::Dark) ? QStringLiteral("dark") : QStringLiteral("light");
    state.uiDensity = (m_uiDensity == UiDensity::Compact) ? QStringLiteral("compact") : QStringLiteral("standard");

    const int cur = currentToolIndex();
    if (cur >= 0 && m_host->state(cur) == ToolHost::State::Ready)
        state.currentToolId = m_host->info(cur).id;
    if (isSplitViewActive())
        state.splitToolId = splitToolId();
    state.aiCopilotVisible = isAiCopilotVisible();

    state.toolPages = m_savedToolPages;
    for (int i = 0; i < toolCount(); ++i) {
        if (const ToolView *view = m_host->view(i)) {
            const int pageIdx = view->currentPage();
            if (pageIdx >= 0)
                state.toolPages.insert(m_host->info(i).id, view->pageInfo(pageIdx).id);
        }
    }
    return state;
}

void MainWindow::applySessionState(const SessionState &state, bool restoreGeometry, bool restoreTool)
{
    for (auto it = state.toolPages.constBegin(); it != state.toolPages.constEnd(); ++it)
        m_savedToolPages.insert(it.key(), it.value());

    if (restoreGeometry && state.windowSize.isValid())
        resize(state.windowSize);

    if (state.logHeight > 0)
        m_preferredLogHeight = state.logHeight;

    setSidebarCollapsed(state.sidebarCollapsed);
    if (state.hasPinnedOverride && m_rail) {
        m_hasPinnedOverride = true;
        m_rail->setPinnedToolIds(state.pinnedToolIds);
    }
    if (!state.recentToolIds.isEmpty()) {
        m_recentToolIds = state.recentToolIds;
        if (m_rail)
            m_rail->setRecentToolIds(m_recentToolIds);
    }

    const ThemeMode mode = (state.themeMode == QLatin1String("dark")) ? ThemeMode::Dark : ThemeMode::Light;
    const UiDensity density = (state.uiDensity == QLatin1String("compact")) ? UiDensity::Compact : UiDensity::Standard;
    if (!state.themeMode.isEmpty() || !state.uiDensity.isEmpty())
        setAppearance(mode, density);

    if (restoreTool && !state.currentToolId.isEmpty())
        selectToolById(state.currentToolId);

    if (restoreTool && !state.splitToolId.isEmpty() && state.splitToolId != currentToolId())
        openSplitToolById(state.splitToolId);
    setAiCopilotVisible(state.aiCopilotVisible);

    if (currentView()) {
        const QString savedPage = m_savedToolPages.value(currentToolId());
        if (!savedPage.isEmpty())
            selectPageById(savedPage);
    }

    setLogPanelVisible(state.logVisible);
}

bool MainWindow::loadSessionState(bool restoreGeometry, bool restoreTool)
{
    const ShellConfig config(m_platform->paths());
    if (!config.exists())
        return false;
    applySessionState(config.load(), restoreGeometry, restoreTool);
    return true;
}

bool MainWindow::saveSessionState(QString *error) const
{
    const ShellConfig config(m_platform->paths());
    return config.save(captureSessionState(), error);
}

void MainWindow::setCloseGuard(std::function<bool(const QString &)> guard)
{
    m_closeGuard = std::move(guard);
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (navigationLocked()) {
        const QString reason = m_platform->gate()->reason();
        bool allow = false;
        if (m_closeGuard) {
            allow = m_closeGuard(reason);
        } else {
            const QVector<NavigationGate::HoldInfo> holds = m_platform->gate()->activeHolds();
            QString detailText;
            if (holds.size() <= 1) {
                detailText = QStringLiteral("当前有任务正在进行（%1）。\n现在退出可能使任务中断，确定退出吗？")
                                 .arg(reason);
            } else {
                QStringList items;
                for (const NavigationGate::HoldInfo &h : holds)
                    items.append(QStringLiteral("• %1").arg(h.reason));
                detailText = QStringLiteral("当前有 %1 项任务正在进行：\n%2\n\n现在退出可能使任务中断，确定退出吗？")
                                 .arg(holds.size())
                                 .arg(items.join(QLatin1Char('\n')));
            }
            const auto answer = QMessageBox::question(
                this, QStringLiteral("任务仍在进行"), detailText,
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
            allow = answer == QMessageBox::Yes;
        }
        if (!allow) {
            event->ignore();
            return;
        }
    }
    QMainWindow::closeEvent(event);
}

} // namespace tw
