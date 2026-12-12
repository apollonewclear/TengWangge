// 外壳与内置工具的 offscreen UI 测试。
// 运行：QT_QPA_PLATFORM=offscreen ctest -R ui_tests
// 设置 TENGWANGGE_SCREENSHOT_DIR 可在关键状态保存截图，便于人工检查。

#include "core/app_info.h"
#include "core/platform_services.h"
#include "core/shell_config.h"
#include "shell/elided_label.h"
#include "shell/ai_copilot_panel.h"
#include "shell/icon_factory.h"
#include "shell/log_panel.h"
#include "shell/main_window.h"
#include "shell/markdown_renderer.h"
#include "shell/quick_launcher.h"
#include "shell/status_strip.h"
#include "shell/theme.h"
#include "shell/tool_host.h"
#include "shell/tool_hub_view.h"
#include "shell/tool_rail.h"
#include "shell/tool_registry.h"
#include "shell/tool_view.h"
#include "tools/builtin_tools.h"
#include "tools/compare/compare_engine.h"
#include "tools/compare/compare_tool.h"
#include "tools/compare/folder_compare_page.h"
#include "tools/compare/ini_compare_page.h"
#include "tools/compare/text_compare_page.h"
#include "tools/compare/three_way_merge_page.h"
#include "tools/custom_scripts/custom_scripts_page.h"
#include "tools/custom_scripts/custom_scripts_tool.h"
#include "tools/deploy/archive_tree_dialog.h"
#include "tools/deploy/config_rules_dialog.h"
#include "shell/frozen_views.h"
#include "shell/page_chrome.h"
#include "tools/deploy/deploy_config_page.h"
#include "tools/deploy/deploy_engine.h"
#include "tools/deploy/deploy_execute_page.h"
#include "tools/deploy/deploy_flow_widget.h"
#include "tools/deploy/deploy_tool.h"
#include "tools/deploy/deploy_verify_page.h"
#include "tools/param_check_high/check_high_page.h"
#include "tools/task_demo/task_demo_tool.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QFileInfo>
#include <QHeaderView>
#include <QProcess>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QSignalSpy>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTabBar>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBlock>
#include <QToolButton>
#include <QVBoxLayout>

#ifdef Q_OS_UNIX
#include <csignal>
#endif

#include <memory>
#include <stdexcept>

using namespace tw;

namespace {

class FakeTool : public ITool
{
public:
    struct Spec
    {
        Spec(QString id_, QString title_, int order_ = 100, int pageCount_ = 2)
            : id(std::move(id_))
            , title(std::move(title_))
            , order(order_)
            , pageCount(pageCount_)
        {
        }

        QString id;
        QString title;
        int order = 100;
        int pageCount = 2;
        QString category;
        QString iconKey = QStringLiteral("info");
        bool failInit = false;
        bool throwInit = false;
        QString pageProblem; // "empty" "dup" "null" "throw" "badid"
    };

    explicit FakeTool(Spec s)
        : spec(std::move(s))
    {
    }

    ToolInfo info() const override
    {
        ToolInfo i;
        i.id = spec.id;
        i.title = spec.title;
        i.summary = spec.title + QStringLiteral("摘要");
        i.iconKey = spec.iconKey;
        i.category = spec.category;
        i.order = spec.order;
        return i;
    }

    bool initialize(const ToolContext &context, QString *error) override
    {
        ++initCalls;
        services = context.services;
        dialogParent = context.dialogParent;
        if (spec.throwInit)
            throw std::runtime_error("boom");
        if (spec.failInit) {
            *error = QStringLiteral("模拟的初始化失败");
            return false;
        }
        return true;
    }

    QVector<ToolPage> createPages() override
    {
        ++createCalls;
        if (spec.pageProblem == QLatin1String("throw"))
            throw std::runtime_error("页面构造异常");
        QVector<ToolPage> pages;
        if (spec.pageProblem == QLatin1String("empty"))
            return pages;
        for (int i = 0; i < spec.pageCount; ++i) {
            auto *w = new QWidget;
            w->setObjectName(QStringLiteral("page-%1-%2").arg(spec.id).arg(i));
            auto *layout = new QVBoxLayout(w);
            auto *edit = new QLineEdit;
            edit->setObjectName(QStringLiteral("edit-%1-%2").arg(spec.id).arg(i));
            layout->addWidget(edit);
            layout->addStretch(1);
            QString id = QStringLiteral("p%1").arg(i);
            if (spec.pageProblem == QLatin1String("dup"))
                id = QStringLiteral("same");
            if (spec.pageProblem == QLatin1String("badid") && i == 0)
                id = QStringLiteral("Bad Id");
            pages.append({PageInfo{id, QStringLiteral("页面%1").arg(i + 1), QString(), QString()}, w});
        }
        if (spec.pageProblem == QLatin1String("null"))
            pages.append({PageInfo{QStringLiteral("nullpage"), QStringLiteral("空"), QString(), QString()},
                          nullptr});
        if (spec.pageProblem == QLatin1String("dupwidget") && !pages.isEmpty())
            pages.append({PageInfo{QStringLiteral("dupwidget"), QStringLiteral("复用"), QString(), QString()},
                          pages.first().widget});
        return pages;
    }

    void activated() override { ++activatedCalls; }
    void pageActivated(const QString &pageId) override { seenPages.append(pageId); }
    void deactivated() override { ++deactivatedCalls; }
    void shutdown() override
    {
        ++shutdownCalls;
        lock.release();
    }

    Spec spec;
    ToolServices services;
    NavigationLock lock;
    QPointer<QWidget> dialogParent;
    QStringList seenPages;
    int initCalls = 0;
    int createCalls = 0;
    int activatedCalls = 0;
    int deactivatedCalls = 0;
    int shutdownCalls = 0;
};

struct Fixture
{
    QTemporaryDir dir;
    PlatformServices *platform = nullptr; // 由窗口持有
    std::unique_ptr<MainWindow> window;
    QVector<FakeTool *> tools;

    explicit Fixture(const QVector<FakeTool::Spec> &specs)
    {
        auto owned = std::make_unique<PlatformServices>(DataPaths(dir.path() + QStringLiteral("/data")));
        platform = owned.get();
        ToolRegistry registry;
        for (const FakeTool::Spec &spec : specs) {
            auto tool = std::make_unique<FakeTool>(spec);
            tools.append(tool.get());
            QString error;
            if (!registry.add(std::move(tool), &error))
                qFatal("registry.add failed: %s", qPrintable(error));
        }
        window = std::make_unique<MainWindow>(std::move(owned), std::move(registry));
    }

    void show()
    {
        window->show();
        QVERIFY2(QTest::qWaitForWindowExposed(window.get()), "window not exposed");
        window->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(window.get()));
    }
};

QVector<FakeTool::Spec> threeTools()
{
    return {{QStringLiteral("alpha"), QStringLiteral("甲工具")},
            {QStringLiteral("beta"), QStringLiteral("乙工具")},
            {QStringLiteral("gamma"), QStringLiteral("丙工具"), 100, 1}};
}

void shot(QWidget *w, const QString &name)
{
    const QString dir = qEnvironmentVariable("TENGWANGGE_SCREENSHOT_DIR");
    if (dir.isEmpty())
        return;
    QApplication::processEvents();
    w->grab().save(dir + QLatin1Char('/') + name + QStringLiteral(".png"), "PNG");
}

} // namespace

class UiTests : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase() { qRegisterMetaType<tw::LogEntry>("tw::LogEntry"); }

    // ---- 注册表 ----
    void registry_ordersByOrderThenInsertion();
    void registry_rejectsBadTools();

    // ---- ToolHost 生命周期 ----
    void host_pagesAreLazyAndCreatedOnce();
    void host_lifecycleCallsAreBalanced();
    void host_pageActivatedFiresOnToolAndTabSwitch();
    void host_failedInitOnlyAffectsThatTool();
    void host_throwingInitIsContained();
    void host_invalidPagesMarkToolUnavailable();
    void host_failedPagesStillShutDownInitializedTool();
    void host_shutdownIsIdempotentAndReleasesLocks();

    // ---- 主窗口：两层导航 ----
    void window_selectsFirstToolAndSyncsRail();
    void window_initialToolIdSkipsDefaultToolCreation();
    void window_sessionStatePersistsAcrossRestarts();
    void window_requestNavigationHonoursGate();
    void window_railClickAndKeyboardSwitchTools();
    void window_pageSelectionIsPerTool();
    void window_breadcrumbAndTitleFollowSelection();
    void window_unavailableToolShowsReasonAndIsSelectable();
    void window_emptyRegistryDoesNotCrash();
    void window_toolHubAndQuickLauncherScaleTo20Tools();
    void phase1_svgIconsPinyinSearchAndToastComponents();
    void phase2_collapsibleSidebarPinnedRecentAndOpenTabs();
    void phase3_darkThemeDensityAndCommandPalette();
    void threeMergedTools_sampleAndRevertAlignment();
    void deploy_batchTemplateReplaceSameKeysInPlace();
    void wave2_splitViewAndIntentBus();
    void deploy_tarSymlinkEscapeRejectedAndRelativeAllowed();
    void customScripts_addPersistExecuteAndSample();
    void aiNextGen_missionControlCopilotMarkdownAndScriptInjection();
    void aiNextGen_hardeningThemeProcessGroupTimeoutAndLayout();
    void v200_darkThemeSecurityPersistenceAndAiContext();

    // ---- 导航锁 ----
    void lock_blocksToolAndPageNavigation();
    void lock_isRefCountedAcrossTools();
    void lock_blocksShortcutsAndRestoresFocus();
    void lock_closeGuardIsConsulted();
    void lock_destroyingWindowWithLockedToolIsSafe();

    // ---- 状态栏 / 日志 ----
    void status_isPerToolAndFollowsSelection();
    void status_infoReturnsToIdle();
    void status_longTextDoesNotWidenWindow();
    void log_filtersByCurrentToolAndShowAll();
    void log_levelSearchFiltersAndExport();
    void log_clearAndToggle();

    // ---- 键盘 ----
    void keyboard_toolAndPageShortcuts();
    void keyboard_f6CyclesFocusZones();

    // ---- 主题 ----
    void theme_stylesheetIsFullyExpanded();
    void theme_iconsRenderForAllKnownKeys();
    void theme_elidedLabelNeverForcesWidth();

    // ---- 内置工具 ----
    void builtin_toolsRegisterAndCreatePages();
    void builtin_taskDemoLocksAndReportsStatus();
    void builtin_taskDemoFailureAndCancel();
    void builtin_taskDemoShutdownMidRunReleasesLock();

    // ---- 文件对比工具（Beyond Compare 风格）----
    void compare_textDiffInlineAndHunkCopy();
    void compare_threeWayMergeAndConflictResolve();
    void compare_iniSectionKeyDiffAndPreserveComments();
    void compare_encodingAutoDetectAndHistory();
    void compare_folderDiffAndUiWorkflow();
    void compare_md5AndSummaryStats();

    // ---- 可配置化平台部署工具 ----
    void deploy_engineExecuteAndOverrideVerify();
    void deploy_largeArchivePipeNoDeadlock();
    void deploy_rollbackErrorPolicyAndHighDensityUi();
    void deploy_attributeCopyFrozenTableAndSampleRevert();
    void deploy_copyPasteMoveDirAndRunAsSecurity();
    void deploy_modifyConfigAndPlanVariables();
    void deploy_crossFileConsistencyAndSqlExecution();
    void deploy_uiWorkflowAndScreenshots();
};

// ---------------------------------------------------------------------------

void UiTests::registry_ordersByOrderThenInsertion()
{
    ToolRegistry registry;
    QVERIFY(registry.add(std::make_unique<FakeTool>(FakeTool::Spec{"c", "C", 50})));
    QVERIFY(registry.add(std::make_unique<FakeTool>(FakeTool::Spec{"a", "A", 10})));
    QVERIFY(registry.add(std::make_unique<FakeTool>(FakeTool::Spec{"b", "B", 50})));
    QCOMPARE(registry.count(), 3);
    QCOMPARE(registry.infoAt(0).id, QStringLiteral("a"));
    QCOMPARE(registry.infoAt(1).id, QStringLiteral("c"));
    QCOMPARE(registry.infoAt(2).id, QStringLiteral("b"));
    QCOMPARE(registry.indexOf(QStringLiteral("b")), 2);
    QCOMPARE(registry.indexOf(QStringLiteral("zzz")), -1);
    QVERIFY(registry.find(QStringLiteral("a")) != nullptr);
    QVERIFY(registry.at(7) == nullptr);
}

void UiTests::registry_rejectsBadTools()
{
    ToolRegistry registry;
    QString error;
    QVERIFY(!registry.add(nullptr, &error));
    QVERIFY(!error.isEmpty());

    QVERIFY(!registry.add(std::make_unique<FakeTool>(FakeTool::Spec{"Bad Id", "标题"}), &error));
    QVERIFY(!registry.add(std::make_unique<FakeTool>(FakeTool::Spec{"ok", "  "}), &error));
    QVERIFY(registry.add(std::make_unique<FakeTool>(FakeTool::Spec{"ok", "标题"}), &error));
    error.clear();
    QVERIFY(!registry.add(std::make_unique<FakeTool>(FakeTool::Spec{"ok", "另一个"}), &error));
    QVERIFY(error.contains(QStringLiteral("ok")));
    QCOMPARE(registry.count(), 1);
}

// ---------------------------------------------------------------------------

void UiTests::host_pagesAreLazyAndCreatedOnce()
{
    Fixture f(threeTools());
    // 窗口构造后只激活了第一个工具。
    QCOMPARE(f.tools[0]->createCalls, 1);
    QCOMPARE(f.tools[1]->createCalls, 0);
    QCOMPARE(f.tools[2]->createCalls, 0);
    QCOMPARE(f.tools[1]->initCalls, 1); // initialize 是急切的

    QVERIFY(f.window->selectTool(1));
    QCOMPARE(f.tools[1]->createCalls, 1);
    ToolView *beta = f.window->currentView();
    QVERIFY(beta);

    QVERIFY(f.window->selectTool(0));
    QVERIFY(f.window->selectTool(1));
    QCOMPARE(f.tools[0]->createCalls, 1);
    QCOMPARE(f.tools[1]->createCalls, 1);
    QCOMPARE(f.window->currentView(), beta); // 同一个视图，没有重建
}

void UiTests::host_lifecycleCallsAreBalanced()
{
    Fixture f(threeTools());
    QCOMPARE(f.tools[0]->activatedCalls, 1);
    QVERIFY(f.window->selectTool(1));
    QCOMPARE(f.tools[0]->deactivatedCalls, 1);
    QCOMPARE(f.tools[1]->activatedCalls, 1);
    QVERIFY(f.window->selectTool(1)); // 重复选择不重复通知
    QCOMPARE(f.tools[1]->activatedCalls, 1);
    QVERIFY(f.window->selectTool(0));
    QCOMPARE(f.tools[0]->activatedCalls, 2);
    QCOMPARE(f.tools[1]->deactivatedCalls, 1);
}

void UiTests::host_pageActivatedFiresOnToolAndTabSwitch()
{
    Fixture f(threeTools());
    QCOMPARE(f.tools[0]->seenPages, QStringList{QStringLiteral("p0")});
    QVERIFY(f.window->selectPage(1));
    QCOMPARE(f.tools[0]->seenPages, (QStringList{QStringLiteral("p0"), QStringLiteral("p1")}));

    QVERIFY(f.window->selectTool(1));
    QCOMPARE(f.tools[1]->seenPages, QStringList{QStringLiteral("p0")});

    // 切回甲工具时应恢复其停留页 p1 并再次通知 pageActivated("p1")
    QVERIFY(f.window->selectTool(0));
    QCOMPARE(f.tools[0]->seenPages.last(), QStringLiteral("p1"));
}

void UiTests::host_failedInitOnlyAffectsThatTool()
{
    QVector<FakeTool::Spec> specs = threeTools();
    specs[0].failInit = true;
    Fixture f(specs);

    ToolHost *host = f.window->toolHost();
    QCOMPARE(host->state(0), ToolHost::State::Failed);
    QCOMPARE(host->state(1), ToolHost::State::Ready);
    QVERIFY(host->error(0).contains(QStringLiteral("模拟的初始化失败")));
    QVERIFY(!f.window->toolRail()->isAvailable(0));
    QVERIFY(f.window->toolRail()->isAvailable(1));

    // 窗口跳过不可用的工具，选中第一个可用工具。
    QCOMPARE(f.window->currentToolIndex(), 1);
    QCOMPARE(f.tools[0]->createCalls, 0);
    QCOMPARE(f.tools[0]->activatedCalls, 0);
    QVERIFY(f.platform->log()->entries(QString(), true).size() >= 1);
}

void UiTests::host_throwingInitIsContained()
{
    QVector<FakeTool::Spec> specs = threeTools();
    specs[1].throwInit = true;
    Fixture f(specs);
    QCOMPARE(f.window->toolHost()->state(1), ToolHost::State::Failed);
    QVERIFY(f.window->toolHost()->error(1).contains(QStringLiteral("boom")));
    QCOMPARE(f.window->toolHost()->state(0), ToolHost::State::Ready);
    QCOMPARE(f.window->toolHost()->state(2), ToolHost::State::Ready);
}

void UiTests::host_invalidPagesMarkToolUnavailable()
{
    for (const QString &problem : {QStringLiteral("empty"), QStringLiteral("dup"), QStringLiteral("null"),
                                   QStringLiteral("throw"), QStringLiteral("badid"),
                                   QStringLiteral("dupwidget")}) {
        QVector<FakeTool::Spec> specs = threeTools();
        specs[1].pageProblem = problem;
        Fixture f(specs);
        QVERIFY2(f.window->selectTool(1), qPrintable(problem));
        QCOMPARE(f.window->toolHost()->state(1), ToolHost::State::Failed);
        QVERIFY2(f.window->currentView() == nullptr, qPrintable(problem));
        QVERIFY(!f.window->toolRail()->isAvailable(1));
        QCOMPARE(f.tools[1]->activatedCalls, 0);
        // 其他工具照常工作
        QVERIFY(f.window->selectTool(2));
        QVERIFY(f.window->currentView() != nullptr);
    }
}

void UiTests::host_failedPagesStillShutDownInitializedTool()
{
    QVector<FakeTool::Spec> specs = threeTools();
    specs[1].pageProblem = QStringLiteral("empty");
    Fixture f(specs);
    QVERIFY(f.window->selectTool(1));
    QCOMPARE(f.window->toolHost()->state(1), ToolHost::State::Failed);
    f.window->toolHost()->shutdown();
    QCOMPARE(f.tools[1]->initCalls, 1);
    QCOMPARE(f.tools[1]->shutdownCalls, 1);
}

void UiTests::host_shutdownIsIdempotentAndReleasesLocks()
{
    Fixture f(threeTools());
    f.tools[0]->lock = f.tools[0]->services.lockNavigation(QStringLiteral("测试"));
    QVERIFY(f.window->navigationLocked());
    f.window->toolHost()->shutdown();
    f.window->toolHost()->shutdown();
    QCOMPARE(f.tools[0]->shutdownCalls, 1);
    QCOMPARE(f.tools[1]->shutdownCalls, 1);
    QVERIFY(!f.window->navigationLocked());
}

// ---------------------------------------------------------------------------

void UiTests::window_selectsFirstToolAndSyncsRail()
{
    Fixture f(threeTools());
    QCOMPARE(f.window->toolCount(), 3);
    QCOMPARE(f.window->currentToolIndex(), 0);
    QCOMPARE(f.window->currentToolId(), QStringLiteral("alpha"));
    QCOMPARE(f.window->toolRail()->currentRow(), 0);
    QCOMPARE(f.window->toolRail()->count(), 3);
    QVERIFY(f.window->selectToolById(QStringLiteral("gamma")));
    QCOMPARE(f.window->toolRail()->currentRow(), 2);
    QVERIFY(!f.window->selectToolById(QStringLiteral("nope")));
    QVERIFY(!f.window->selectTool(9));
    QVERIFY(!f.window->selectTool(-1));
    QCOMPARE(f.window->currentToolIndex(), 2);
}

void UiTests::window_initialToolIdSkipsDefaultToolCreation()
{
    QTemporaryDir dir;
    auto owned = std::make_unique<PlatformServices>(DataPaths(dir.path() + QStringLiteral("/data")));
    ToolRegistry registry;
    QVector<FakeTool *> tools;
    for (const FakeTool::Spec &spec : threeTools()) {
        auto tool = std::make_unique<FakeTool>(spec);
        tools.append(tool.get());
        QVERIFY(registry.add(std::move(tool)));
    }
    MainWindow window(std::move(owned), std::move(registry), nullptr, QStringLiteral("beta"));
    QCOMPARE(window.currentToolIndex(), 1);
    QCOMPARE(window.currentToolId(), QStringLiteral("beta"));
    QCOMPARE(tools[0]->createCalls, 0);
    QCOMPARE(tools[0]->activatedCalls, 0);
    QCOMPARE(tools[1]->createCalls, 1);
    QCOMPARE(tools[1]->activatedCalls, 1);
}

void UiTests::window_sessionStatePersistsAcrossRestarts()
{
    QTemporaryDir dir;
    const DataPaths paths(dir.path() + QStringLiteral("/data"));

    {
        ToolRegistry registry;
        for (const FakeTool::Spec &spec : threeTools())
            QVERIFY(registry.add(std::make_unique<FakeTool>(spec)));
        MainWindow first(std::make_unique<PlatformServices>(paths), std::move(registry));
        first.resize(1060, 680);
        QVERIFY(first.selectToolById(QStringLiteral("beta")));
        QVERIFY(first.selectPageById(QStringLiteral("p1")));
        first.setLogPanelVisible(true);
        QString err;
        QVERIFY2(first.saveSessionState(&err), qPrintable(err));
    }

    const SessionState saved = ShellConfig(paths).load();
    QCOMPARE(saved.currentToolId, QStringLiteral("beta"));

    ToolRegistry registry2;
    QVector<FakeTool *> tools2;
    for (const FakeTool::Spec &spec : threeTools()) {
        auto t = std::make_unique<FakeTool>(spec);
        tools2.append(t.get());
        QVERIFY(registry2.add(std::move(t)));
    }
    MainWindow second(std::make_unique<PlatformServices>(paths), std::move(registry2),
                      nullptr, saved.currentToolId);
    second.applySessionState(saved, true, false);

    QCOMPARE(second.currentToolId(), QStringLiteral("beta"));
    QCOMPARE(second.currentView()->currentPage(), 1);
    QVERIFY(second.isLogPanelVisible());
    QCOMPARE(second.size(), QSize(1060, 680));
    QCOMPARE(tools2[0]->createCalls, 0);
}

void UiTests::window_requestNavigationHonoursGate()
{
    Fixture f(threeTools());
    QCOMPARE(f.window->currentToolId(), QStringLiteral("alpha"));

    // 正常受控跨工具 + 指定页面跳转
    f.tools[0]->services.requestNavigation(QStringLiteral("beta"), QStringLiteral("p1"));
    QCOMPARE(f.window->currentToolId(), QStringLiteral("beta"));
    QCOMPARE(f.window->currentView()->currentPage(), 1);

    // Wave 2：单工具运行态锁不阻断跨工具切换，但拒绝忙工具自身页内切换
    f.tools[1]->lock = f.tools[1]->services.lockNavigation(QStringLiteral("正在计算"));
    f.tools[1]->services.requestNavigation(QStringLiteral("beta"), QStringLiteral("p0"));
    QCOMPARE(f.window->currentToolId(), QStringLiteral("beta"));
    QCOMPARE(f.window->currentView()->currentPage(), 1);
    f.tools[1]->services.requestNavigation(QStringLiteral("alpha"), QStringLiteral("p0"));
    QCOMPARE(f.window->currentToolId(), QStringLiteral("alpha"));
    f.tools[1]->lock.release();
}

void UiTests::window_railClickAndKeyboardSwitchTools()
{
    Fixture f(threeTools());
    f.show();
    ToolRail *rail = f.window->toolRail();
    rail->setFocus();
    QTest::keyClick(rail, Qt::Key_Down);
    QCOMPARE(f.window->currentToolIndex(), 1);
    QTest::keyClick(rail, Qt::Key_Down);
    QCOMPARE(f.window->currentToolIndex(), 2);
    QTest::keyClick(rail, Qt::Key_Down); // 到底不循环
    QCOMPARE(f.window->currentToolIndex(), 2);
    QTest::keyClick(rail, Qt::Key_Up);
    QCOMPARE(f.window->currentToolIndex(), 1);

    const QRect r = rail->visualItemRect(rail->item(0));
    QTest::mouseClick(rail->viewport(), Qt::LeftButton, Qt::NoModifier, r.center());
    QCOMPARE(f.window->currentToolIndex(), 0);
    QCOMPARE(f.window->toolStack()->currentWidget(), f.window->currentView());
    shot(f.window.get(), QStringLiteral("ui-rail-focus"));
}

void UiTests::window_pageSelectionIsPerTool()
{
    Fixture f(threeTools());
    QVERIFY(f.window->selectPage(1));
    QCOMPARE(f.window->currentView()->currentPage(), 1);
    QVERIFY(f.window->selectTool(1));
    QCOMPARE(f.window->currentView()->currentPage(), 0);
    QVERIFY(f.window->selectPageById(QStringLiteral("p1")));
    QVERIFY(!f.window->selectPageById(QStringLiteral("none")));
    QVERIFY(f.window->selectTool(0));
    QCOMPARE(f.window->currentView()->currentPage(), 1);
    QVERIFY(f.window->selectTool(1));
    QCOMPARE(f.window->currentView()->currentPage(), 1);

    QVERIFY(!f.window->selectPage(5));
    QVERIFY(!f.window->stepPage(+1)); // 已经是最后一页
    QVERIFY(f.window->stepPage(-1));
    QVERIFY(!f.window->stepPage(-1)); // 第一页
    QCOMPARE(f.window->currentView()->currentPage(), 0);
}

void UiTests::window_breadcrumbAndTitleFollowSelection()
{
    Fixture f(threeTools());
    auto *tool = f.window->findChild<QLabel *>(QStringLiteral("breadcrumbTool"));
    auto *page = f.window->findChild<QLabel *>(QStringLiteral("breadcrumbPage"));
    QVERIFY(tool && page);
    QCOMPARE(tool->text(), QStringLiteral("甲工具"));
    QCOMPARE(page->text(), QStringLiteral("页面1"));
    QVERIFY(f.window->windowTitle().contains(QStringLiteral("甲工具")));

    f.window->selectPage(1);
    QCOMPARE(page->text(), QStringLiteral("页面2"));
    QVERIFY(f.window->windowTitle().contains(QStringLiteral("页面2")));

    f.window->selectTool(1);
    QCOMPARE(tool->text(), QStringLiteral("乙工具"));
    QCOMPARE(page->text(), QStringLiteral("页面1"));
}

void UiTests::window_unavailableToolShowsReasonAndIsSelectable()
{
    QVector<FakeTool::Spec> specs = threeTools();
    specs[1].failInit = true;
    Fixture f(specs);
    f.show();
    QVERIFY(f.window->selectTool(1));
    QCOMPARE(f.window->currentToolIndex(), 1);
    QCOMPARE(f.window->currentView(), static_cast<ToolView *>(nullptr));
    auto *view = f.window->toolStack()->currentWidget();
    QVERIFY(view);
    QCOMPARE(view->objectName(), QStringLiteral("unavailableView"));
    auto *reason = view->findChild<QLabel *>(QStringLiteral("unavailableReason"));
    QVERIFY(reason && reason->text().contains(QStringLiteral("模拟的初始化失败")));
    QCOMPARE(f.window->statusStrip()->status().state, StatusState::Error);
    QCOMPARE(f.tools[1]->activatedCalls, 0);
    shot(f.window.get(), QStringLiteral("ui-unavailable"));

    // 回到可用工具后状态栏恢复
    QVERIFY(f.window->selectTool(0));
    QCOMPARE(f.window->statusStrip()->status().state, StatusState::Idle);
}

void UiTests::window_emptyRegistryDoesNotCrash()
{
    QTemporaryDir dir;
    auto platform = std::make_unique<PlatformServices>(DataPaths(dir.path() + QStringLiteral("/d")));
    MainWindow window(std::move(platform), ToolRegistry());
    window.show();
    QCOMPARE(window.toolCount(), 0);
    QCOMPARE(window.currentToolIndex(), -1);
    QVERIFY(!window.selectTool(0));
    QVERIFY(!window.stepTool(1));
    QVERIFY(!window.stepPage(1));
    window.cycleFocus();
    shot(&window, QStringLiteral("ui-empty"));
}

void UiTests::window_toolHubAndQuickLauncherScaleTo20Tools()
{
    const QStringList cats = {QStringLiteral("文件与对比"), QStringLiteral("配置核对"),
                              QStringLiteral("日志分析"), QStringLiteral("运维诊断"),
                              QStringLiteral("系统环境")};
    const QStringList icons = {QStringLiteral("compare"), QStringLiteral("info"),
                               QStringLiteral("log"), QStringLiteral("scan"),
                               QStringLiteral("environment")};

    QVector<FakeTool::Spec> specs;
    QVector<ToolInfo> infos;
    QVector<bool> avail;
    for (int i = 0; i < 20; ++i) {
        FakeTool::Spec s(QStringLiteral("tool-%1").arg(i + 1, 2, 10, QLatin1Char('0')),
                         QStringLiteral("业务工具%1").arg(i + 1),
                         10 + i, 1);
        s.category = cats.at(i % cats.size());
        s.iconKey = icons.at(i % icons.size());
        specs.append(s);

        ToolInfo ti;
        ti.id = s.id;
        ti.title = s.title;
        ti.summary = s.title + QStringLiteral("摘要");
        ti.iconKey = s.iconKey;
        ti.category = s.category;
        ti.order = s.order;
        infos.append(ti);
        avail.append(true);
    }

    Fixture f(specs);
    f.window->resize(1180, 740);
    f.show();

    // 20 个工具注册后窗口最小宽度仍受控，不撑爆顶栏
    QVERIFY(f.window->minimumSizeHint().width() <= 900);
    QCOMPARE(f.window->toolCount(), 20);
    QVERIFY(!f.window->isToolHubVisible());

    // 打开「工具中心」：验证 5 大分类、20 张卡片、按分类与关键字筛选
    f.window->showToolHub(true);
    QVERIFY(f.window->isToolHubVisible());
    QCOMPARE(f.window->toolHub()->categoryCount(), 5);
    QCOMPARE(f.window->toolHub()->visibleCardCount(), 20);
    shot(f.window.get(), QStringLiteral("ui-hub-20tools"));

    f.window->toolHub()->selectCategory(QStringLiteral("运维诊断"));
    QCOMPARE(f.window->toolHub()->visibleCardCount(), 4);
    f.window->toolHub()->setSearchText(QStringLiteral("tool-19"));
    QCOMPARE(f.window->toolHub()->visibleCardCount(), 1);

    // 验证 Ctrl+K 快速搜索弹窗过滤
    QuickLauncherDialog dlg(f.window.get());
    dlg.setTools(infos, avail);
    QCOMPARE(dlg.matchedCount(), 20);
    dlg.setQuery(QStringLiteral("配置核对"));
    QCOMPARE(dlg.matchedCount(), 4);
    dlg.setQuery(QStringLiteral("tool-17"));
    QCOMPARE(dlg.matchedCount(), 1);

    // 选择第 17 个工具后自动退出工具中心并切换过去
    QVERIFY(f.window->selectTool(16));
    QVERIFY(!f.window->isToolHubVisible());
    QCOMPARE(f.window->currentToolId(), QStringLiteral("tool-17"));
}

// ---------------------------------------------------------------------------

void UiTests::lock_blocksToolAndPageNavigation()
{
    Fixture f(threeTools());
    f.show();
    QVERIFY(f.window->toolRail()->isEnabled());
    QVERIFY(f.window->currentView()->tabBar()->isEnabled());

    // Wave 2：单工具锁仅禁用忙工具自身的页面条并显示运行态徽章，允许自由切换到其他工具
    f.tools[0]->lock = f.tools[0]->services.lockNavigation(QStringLiteral("正在部署"));
    QVERIFY(f.window->navigationLocked());
    QVERIFY(f.window->isToolBusy(QStringLiteral("alpha")));
    QVERIFY(!f.window->isToolBusy(QStringLiteral("beta")));
    QVERIFY(f.window->toolRail()->isEnabled());
    QVERIFY(f.window->toolRail()->isToolBusy(0));
    QVERIFY(!f.window->toolRail()->isToolBusy(1));
    QVERIFY(!f.window->currentView()->tabBar()->isEnabled());
    QVERIFY(f.window->statusStrip()->isLockShown());
    QVERIFY(f.window->statusStrip()->lockText().contains(QStringLiteral("正在部署")));
    QApplication::processEvents();
    auto *chip = f.window->statusStrip()->findChild<QLabel *>(QStringLiteral("statusLockChip"));
    QVERIFY(chip);
    QVERIFY(chip->isVisible());
    QVERIFY(chip->width() > 40);

    // 忙工具内部页面条不可切换，但可以自由切换到其他空闲工具
    QVERIFY(!f.window->selectPage(1));
    QVERIFY(!f.window->stepPage(1));
    shot(f.window.get(), QStringLiteral("ui-locked"));
    QVERIFY(f.window->selectTool(1));
    QCOMPARE(f.window->currentToolIndex(), 1);
    QVERIFY(f.window->currentView()->tabBar()->isEnabled());
    QVERIFY(f.window->selectPage(1));

    // 切回忙工具后其页面条仍处于禁用保护态，且忙标签不可关闭
    QVERIFY(f.window->selectTool(0));
    QVERIFY(!f.window->currentView()->tabBar()->isEnabled());
    const int tabCountBefore = f.window->openToolTabCount();
    f.window->closeToolTab(0);
    QCOMPARE(f.window->openToolTabCount(), tabCountBefore);

    f.tools[0]->lock.release();
    QVERIFY(!f.window->navigationLocked());
    QVERIFY(!f.window->toolRail()->isToolBusy(0));
    QVERIFY(f.window->currentView()->tabBar()->isEnabled());
    QVERIFY(!f.window->statusStrip()->isLockShown());
    QVERIFY(f.window->selectPage(1));
}

void UiTests::lock_isRefCountedAcrossTools()
{
    Fixture f(threeTools());
    f.tools[0]->lock = f.tools[0]->services.lockNavigation(QStringLiteral("任务一"));
    f.tools[1]->lock = f.tools[1]->services.lockNavigation(QStringLiteral("任务二"));
    QCOMPARE(f.platform->gate()->holdCount(), 2);
    QVERIFY(f.window->toolRail()->isToolBusy(0));
    QVERIFY(f.window->toolRail()->isToolBusy(1));
    f.tools[1]->lock.release();
    QVERIFY(f.window->navigationLocked());
    QVERIFY(f.window->toolRail()->isToolBusy(0));
    QVERIFY(!f.window->toolRail()->isToolBusy(1));
    QVERIFY(f.window->statusStrip()->lockText().contains(QStringLiteral("任务一")));
    f.tools[0]->lock.release();
    QVERIFY(!f.window->navigationLocked());
    QVERIFY(f.window->selectTool(2));
}

void UiTests::lock_blocksShortcutsAndRestoresFocus()
{
    Fixture f(threeTools());
    f.show();
    f.window->toolRail()->setFocus();
    QTRY_VERIFY(f.window->toolRail()->hasFocus());

    // 忙工具内部页切换快捷键受保护，但跨工具切换快捷键保持畅通
    f.tools[0]->lock = f.tools[0]->services.lockNavigation(QStringLiteral("忙"));
    QTest::keyClick(f.window.get(), Qt::Key_PageDown, Qt::ControlModifier);
    QCOMPARE(f.window->currentView()->currentPage(), 0);
    QTest::keyClick(f.window.get(), Qt::Key_2, Qt::ControlModifier);
    QCOMPARE(f.window->currentToolIndex(), 1);

    f.tools[0]->lock.release();
    QVERIFY(!f.window->navigationLocked());
}

void UiTests::lock_closeGuardIsConsulted()
{
    Fixture f(threeTools());
    f.show();
    QString seenReason;
    bool allow = false;
    f.window->setCloseGuard([&](const QString &reason) {
        seenReason = reason;
        return allow;
    });

    // 没有锁时不询问
    f.tools[0]->lock = f.tools[0]->services.lockNavigation(QStringLiteral("长任务"));
    QVERIFY(!f.window->close());
    QCOMPARE(seenReason, QStringLiteral("长任务"));
    QVERIFY(f.window->isVisible());

    allow = true;
    QVERIFY(f.window->close());
    QVERIFY(!f.window->isVisible());
}

void UiTests::lock_destroyingWindowWithLockedToolIsSafe()
{
    auto fixture = std::make_unique<Fixture>(threeTools());
    fixture->tools[0]->lock = fixture->tools[0]->services.lockNavigation(QStringLiteral("x"));
    fixture->tools[1]->lock = fixture->tools[1]->services.lockNavigation(QStringLiteral("y"));
    fixture->window.reset(); // 不应崩溃，也不应访问已销毁的平台服务
    QVERIFY(true);
}

// ---------------------------------------------------------------------------

void UiTests::status_isPerToolAndFollowsSelection()
{
    Fixture f(threeTools());
    QCOMPARE(f.window->statusStrip()->status().state, StatusState::Idle);

    f.tools[0]->services.showStatus(StatusState::Busy, QStringLiteral("甲在忙"));
    QCOMPARE(f.window->statusStrip()->status().state, StatusState::Busy);
    QCOMPARE(f.window->statusStrip()->statusText(), QStringLiteral("甲在忙"));

    // 其他工具写状态不影响当前显示
    f.tools[1]->services.showStatus(StatusState::Error, QStringLiteral("乙出错"));
    QCOMPARE(f.window->statusStrip()->statusText(), QStringLiteral("甲在忙"));

    QVERIFY(f.window->selectTool(1));
    QCOMPARE(f.window->statusStrip()->status().state, StatusState::Error);
    QCOMPARE(f.window->statusStrip()->statusText(), QStringLiteral("乙出错"));

    QVERIFY(f.window->selectTool(0));
    QCOMPARE(f.window->statusStrip()->statusText(), QStringLiteral("甲在忙"));

    f.tools[0]->services.clearStatus();
    QCOMPARE(f.window->statusStrip()->status().state, StatusState::Idle);
    QCOMPARE(f.window->statusStrip()->statusText(), StatusBoard::idleText());
}

void UiTests::status_infoReturnsToIdle()
{
    Fixture f(threeTools());
    f.tools[0]->services.showStatus(StatusState::Success, QStringLiteral("完成了"), 30);
    QCOMPARE(f.window->statusStrip()->status().state, StatusState::Success);
    QTRY_COMPARE_WITH_TIMEOUT(f.window->statusStrip()->status().state, StatusState::Idle, 2000);

    // 进行中状态不会自己消失
    f.tools[0]->services.showStatus(StatusState::Busy, QStringLiteral("还在跑"));
    QTest::qWait(60);
    QCOMPARE(f.window->statusStrip()->status().state, StatusState::Busy);
}

void UiTests::status_longTextDoesNotWidenWindow()
{
    Fixture f(threeTools());
    f.show();
    const int before = f.window->minimumSizeHint().width();
    f.tools[0]->services.showStatus(StatusState::Error, QString(600, QChar(0x9519)));
    f.tools[0]->lock = f.tools[0]->services.lockNavigation(QString(300, QChar(0x9501)));
    QCOMPARE(f.window->minimumSizeHint().width(), before);
    QVERIFY(f.window->width() <= qMax(f.window->minimumWidth(), 1180));
    shot(f.window.get(), QStringLiteral("ui-long-status"));
}

void UiTests::log_filtersByCurrentToolAndShowAll()
{
    Fixture f(threeTools());
    LogPanel *panel = f.window->logPanel();
    f.tools[0]->services.logInfo(QStringLiteral("来自甲"));
    f.tools[1]->services.logWarning(QStringLiteral("来自乙"));

    QVERIFY(panel->plainText().contains(QStringLiteral("来自甲")));
    QVERIFY(!panel->plainText().contains(QStringLiteral("来自乙")));
    QVERIFY(panel->plainText().contains(QStringLiteral("启动"))); // 平台条目始终可见

    QVERIFY(f.window->selectTool(1));
    QVERIFY(panel->plainText().contains(QStringLiteral("来自乙")));
    QVERIFY(!panel->plainText().contains(QStringLiteral("来自甲")));

    panel->setShowsAllTools(true);
    QVERIFY(panel->plainText().contains(QStringLiteral("来自甲")));
    QVERIFY(panel->plainText().contains(QStringLiteral("来自乙")));
    QVERIFY(panel->plainText().contains(QStringLiteral("甲工具")));
    QVERIFY(panel->plainText().contains(QStringLiteral("乙工具")));

    f.tools[2]->services.logError(QStringLiteral("来自丙"));
    QVERIFY(panel->plainText().contains(QStringLiteral("来自丙")));
}

void UiTests::log_levelSearchFiltersAndExport()
{
    Fixture f(threeTools());
    LogPanel *panel = f.window->logPanel();
    f.tools[0]->services.logInfo(QStringLiteral("普通消息-alpha"));
    f.tools[0]->services.logWarning(QStringLiteral("告警消息-needle"));
    f.tools[0]->services.logError(QStringLiteral("故障消息-omega"));

    panel->setLevelFilter(LogPanel::LevelFilter::WarningAndError);
    QVERIFY(!panel->plainText().contains(QStringLiteral("普通消息-alpha")));
    QVERIFY(panel->plainText().contains(QStringLiteral("告警消息-needle")));
    QVERIFY(panel->plainText().contains(QStringLiteral("故障消息-omega")));

    panel->setLevelFilter(LogPanel::LevelFilter::ErrorOnly);
    QVERIFY(!panel->plainText().contains(QStringLiteral("告警消息-needle")));
    QVERIFY(panel->plainText().contains(QStringLiteral("故障消息-omega")));

    panel->setLevelFilter(LogPanel::LevelFilter::All);
    panel->setSearchText(QStringLiteral("needle"));
    QVERIFY(!panel->plainText().contains(QStringLiteral("普通消息-alpha")));
    QVERIFY(panel->plainText().contains(QStringLiteral("告警消息-needle")));
    QVERIFY(!panel->plainText().contains(QStringLiteral("故障消息-omega")));

    const QString outPath = f.dir.filePath(QStringLiteral("exported.log"));
    QString err;
    QVERIFY2(panel->exportToFile(outPath, &err), qPrintable(err));
    QFile exported(outPath);
    QVERIFY(exported.open(QIODevice::ReadOnly | QIODevice::Text));
    const QString diskText = QString::fromUtf8(exported.readAll());
    QVERIFY(diskText.contains(QStringLiteral("告警消息-needle")));
    QVERIFY(!diskText.contains(QStringLiteral("普通消息-alpha")));
}

void UiTests::log_clearAndToggle()
{
    Fixture f(threeTools());
    f.show();
    // 底部消息日志区默认常驻展开，方便实时查看平台与工具输出
    QVERIFY(f.window->isLogPanelVisible());
    QPushButton *toggle = f.window->statusStrip()->logToggle();
    QVERIFY(toggle->isChecked());

    toggle->click();
    QVERIFY(!f.window->isLogPanelVisible());
    QVERIFY(!toggle->isChecked());

    toggle->click();
    QVERIFY(f.window->isLogPanelVisible());
    QVERIFY(toggle->isChecked());

    f.window->setLogPanelVisible(false);
    QVERIFY(!f.window->isLogPanelVisible());
    QVERIFY(!toggle->isChecked());

    f.window->setLogPanelVisible(true);
    f.tools[0]->services.logInfo(QStringLiteral("一条日志"));
    QVERIFY(f.window->logPanel()->plainText().contains(QStringLiteral("一条日志")));
    auto *clear = f.window->logPanel()->findChild<QPushButton *>(QStringLiteral("logClear"));
    QVERIFY(clear);
    clear->click();
    QVERIFY(f.window->logPanel()->plainText().isEmpty());
    QCOMPARE(f.platform->log()->size(), 0);

    auto *close = f.window->logPanel()->findChild<QPushButton *>(QStringLiteral("logClose"));
    QVERIFY(close);
    close->click();
    QVERIFY(!f.window->isLogPanelVisible());
    QVERIFY(!toggle->isChecked());
}

// ---------------------------------------------------------------------------

void UiTests::keyboard_toolAndPageShortcuts()
{
    Fixture f(threeTools());
    f.show();
    QTest::keyClick(f.window.get(), Qt::Key_3, Qt::ControlModifier);
    QCOMPARE(f.window->currentToolIndex(), 2);
    // 单页面工具（丙工具 pageCount=1）自动隐藏顶部二层页签条
    QVERIFY(!f.window->currentView()->tabBar()->isVisible());

    QTest::keyClick(f.window.get(), Qt::Key_9, Qt::ControlModifier); // 不存在的第 9 个：忽略
    QCOMPARE(f.window->currentToolIndex(), 2);
    QTest::keyClick(f.window.get(), Qt::Key_Up, Qt::AltModifier);
    QCOMPARE(f.window->currentToolIndex(), 1);
    QTest::keyClick(f.window.get(), Qt::Key_Up, Qt::AltModifier);
    QCOMPARE(f.window->currentToolIndex(), 0);
    // 多页面工具（甲工具 pageCount=2）自动显示顶部二层页签条
    QVERIFY(f.window->currentView()->tabBar()->isVisible());
    QTest::keyClick(f.window.get(), Qt::Key_Up, Qt::AltModifier); // 到头不循环
    QCOMPARE(f.window->currentToolIndex(), 0);

    QTest::keyClick(f.window.get(), Qt::Key_PageDown, Qt::ControlModifier);
    QCOMPARE(f.window->currentView()->currentPage(), 1);
    QTest::keyClick(f.window.get(), Qt::Key_PageDown, Qt::ControlModifier);
    QCOMPARE(f.window->currentView()->currentPage(), 1);
    QTest::keyClick(f.window.get(), Qt::Key_PageUp, Qt::ControlModifier);
    QCOMPARE(f.window->currentView()->currentPage(), 0);

    QVERIFY(f.window->isLogPanelVisible());
    QTest::keyClick(f.window.get(), Qt::Key_L, Qt::ControlModifier);
    QVERIFY(!f.window->isLogPanelVisible());
    QTest::keyClick(f.window.get(), Qt::Key_L, Qt::ControlModifier);
    QVERIFY(f.window->isLogPanelVisible());
}

void UiTests::keyboard_f6CyclesFocusZones()
{
    Fixture f(threeTools());
    f.show();
    f.window->setLogPanelVisible(true);
    f.window->toolRail()->setFocus();

    ToolView *view = f.window->currentView();
    QWidget *pageEdit = view->pageWidget(0)->findChild<QLineEdit *>();
    QVERIFY(pageEdit);

    f.window->cycleFocus();
    QCOMPARE(QApplication::focusWidget(), view->tabBar());
    shot(f.window.get(), QStringLiteral("ui-tabs-focus"));
    f.window->cycleFocus();
    QCOMPARE(QApplication::focusWidget(), pageEdit);
    f.window->cycleFocus();
    QCOMPARE(QApplication::focusWidget(), f.window->logPanel()->view());
    f.window->cycleFocus();
    QCOMPARE(QApplication::focusWidget(), f.window->statusStrip()->logToggle());
    f.window->cycleFocus();
    QCOMPARE(QApplication::focusWidget(), f.window->toolRail());

    // 页面条上的方向键切页
    f.window->cycleFocus();
    QTest::keyClick(view->tabBar(), Qt::Key_Right);
    QCOMPARE(view->currentPage(), 1);
    QTest::keyClick(view->tabBar(), Qt::Key_Left);
    QCOMPARE(view->currentPage(), 0);
}

// ---------------------------------------------------------------------------

void UiTests::theme_stylesheetIsFullyExpanded()
{
    const QString qss = Theme::workbench().styleSheet();
    QVERIFY2(!qss.isEmpty(), "theme.qss resource missing from static library");
    QVERIFY2(!qss.contains(QLatin1Char('@')), "unexpanded @token@ left in stylesheet");
    QVERIFY(qss.contains(QStringLiteral("#topBar")));
    QVERIFY(qss.contains(QStringLiteral("#pageTabs")));
    QVERIFY(qss.contains(QStringLiteral("#statusStrip")));

    const QMap<QString, QString> tokens{{QStringLiteral("a"), QStringLiteral("#123456")}};
    QCOMPARE(Theme::expand(QStringLiteral("x:@a@;y:@a@"), tokens), QStringLiteral("x:#123456;y:#123456"));
    QCOMPARE(Theme::expand(QStringLiteral("@missing@"), tokens), QStringLiteral("@missing@"));
}

void UiTests::theme_iconsRenderForAllKnownKeys()
{
    for (const QString &key : IconFactory::knownKeys() + QStringList{QString(), QStringLiteral("no-such")}) {
        const QPixmap pixmap = IconFactory::pixmap(key, 16, Qt::black);
        QVERIFY2(!pixmap.isNull(), qPrintable(key));
        const QImage image = pixmap.toImage();
        bool painted = false;
        for (int y = 0; y < image.height() && !painted; ++y)
            for (int x = 0; x < image.width(); ++x)
                if (qAlpha(image.pixel(x, y)) > 0) {
                    painted = true;
                    break;
                }
        QVERIFY2(painted, qPrintable(key));
    }
}

void UiTests::theme_elidedLabelNeverForcesWidth()
{
    ElidedLabel label;
    label.setFullText(QString(500, QChar(0x5b57)));
    QCOMPARE(label.minimumSizeHint().width(), 0);
    QCOMPARE(label.sizeHint().width(), 0);
    label.resize(120, 24);
    label.show();
    QVERIFY(label.text().endsWith(QChar(0x2026)));
    QVERIFY(label.text().size() < 500);
    QCOMPARE(label.toolTip().size(), 500);
    label.setFullText(QStringLiteral("短"));
    QCOMPARE(label.text(), QStringLiteral("短"));
}

// ---------------------------------------------------------------------------

void UiTests::builtin_toolsRegisterAndCreatePages()
{
    QTemporaryDir dir;
    ToolRegistry registry;
    QString error;
    QVERIFY2(registerBuiltinTools(registry, &error), qPrintable(error));
    QVERIFY(registry.count() >= 2);

    auto platform = std::make_unique<PlatformServices>(DataPaths(dir.path() + QStringLiteral("/d")));
    PlatformServices *platformPtr = platform.get();
    MainWindow window(std::move(platform), std::move(registry));
    window.resize(1180, 760);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    for (int i = 0; i < window.toolCount(); ++i) {
        QCOMPARE(window.toolHost()->state(i), ToolHost::State::Ready);
        QVERIFY(window.selectTool(i));
        QVERIFY(window.currentView() != nullptr);
        QVERIFY(window.currentView()->pageCount() >= 1);
        const QString id = window.currentToolId();
        shot(&window, QStringLiteral("builtin-%1").arg(id));
    }
    // 每个工具的数据只落在隔离目录之下
    const QString root = platformPtr->paths().root();
    QVERIFY(root.startsWith(dir.path()));
    window.selectToolById(QStringLiteral("welcome"));
    window.selectPageById(QStringLiteral("keys"));
    shot(&window, QStringLiteral("builtin-welcome-keys"));
}

void UiTests::builtin_taskDemoLocksAndReportsStatus()
{
    QTemporaryDir dir;
    ToolRegistry registry;
    auto tool = std::make_unique<TaskDemoTool>(2);
    TaskDemoTool *demo = tool.get();
    QVERIFY(registry.add(std::make_unique<FakeTool>(FakeTool::Spec{"other", "其他"})));
    QVERIFY(registry.add(std::move(tool)));

    auto platform = std::make_unique<PlatformServices>(DataPaths(dir.path() + QStringLiteral("/d")));
    PlatformServices *platformPtr = platform.get();
    MainWindow window(std::move(platform), std::move(registry));
    window.show();
    QVERIFY(window.selectToolById(QStringLiteral("task-demo")));

    TaskDemoPage *page = demo->taskPage();
    QVERIFY(page);
    QVERIFY(!page->isRunning());
    QVERIFY(!page->cancelButton()->isEnabled());

    QSignalSpy finished(page, &TaskDemoPage::finished);
    page->startButton()->click();
    QVERIFY(page->isRunning());
    QVERIFY(window.navigationLocked());
    QVERIFY(window.isToolBusy(QStringLiteral("task-demo")));
    QVERIFY(!page->startButton()->isEnabled());
    QCOMPARE(window.statusStrip()->status().state, StatusState::Busy);
    QVERIFY(window.statusStrip()->lockText().contains(QStringLiteral("演示任务")));
    // Wave 2：任务运行期间依然可以自由切去其他工具，后台任务照常推进完成
    QVERIFY(window.selectToolById(QStringLiteral("other")));
    QVERIFY(window.selectToolById(QStringLiteral("task-demo")));

    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 3000);
    QVERIFY(finished.first().first().toBool());
    QVERIFY(!window.navigationLocked());
    QCOMPARE(window.statusStrip()->status().state, StatusState::Success);
    QCOMPARE(page->progress(), 100);
    QVERIFY(window.selectToolById(QStringLiteral("other")));

    bool sawStart = false;
    bool sawDone = false;
    for (const LogEntry &entry : platformPtr->log()->entries(QStringLiteral("task-demo"))) {
        sawStart = sawStart || entry.message.contains(QStringLiteral("开始"));
        sawDone = sawDone || (entry.level == LogLevel::Success);
    }
    QVERIFY(sawStart && sawDone);
}

void UiTests::builtin_taskDemoFailureAndCancel()
{
    QTemporaryDir dir;
    ToolRegistry registry;
    auto tool = std::make_unique<TaskDemoTool>(2);
    TaskDemoTool *demo = tool.get();
    QVERIFY(registry.add(std::move(tool)));
    auto platform = std::make_unique<PlatformServices>(DataPaths(dir.path() + QStringLiteral("/d")));
    MainWindow window(std::move(platform), std::move(registry));
    window.show();

    TaskDemoPage *page = demo->taskPage();
    QVERIFY(page);

    // 失败：锁释放、状态为错误、日志有错误级别
    QSignalSpy finished(page, &TaskDemoPage::finished);
    page->failCheck()->setChecked(true);
    page->startButton()->click();
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 3000);
    QVERIFY(!finished.first().first().toBool());
    QVERIFY(!window.navigationLocked());
    QCOMPARE(window.statusStrip()->status().state, StatusState::Error);
    shot(&window, QStringLiteral("ui-task-error"));

    // 取消
    page->failCheck()->setChecked(false);
    page->startButton()->click();
    QVERIFY(window.navigationLocked());
    shot(&window, QStringLiteral("ui-task-busy"));
    page->cancelButton()->click();
    QVERIFY(!window.navigationLocked());
    QVERIFY(!page->isRunning());
    QCOMPARE(finished.count(), 2);
    QVERIFY(!finished.last().first().toBool());
}

void UiTests::builtin_taskDemoShutdownMidRunReleasesLock()
{
    QTemporaryDir dir;
    ToolRegistry registry;
    registry.add(std::make_unique<TaskDemoTool>(500));
    auto platform = std::make_unique<PlatformServices>(DataPaths(dir.path() + QStringLiteral("/d")));
    PlatformServices *platformPtr = platform.get();
    auto window = std::make_unique<MainWindow>(std::move(platform), std::move(registry));
    window->toolStack()->currentWidget()->findChild<QPushButton *>()->click();
    QVERIFY(window->navigationLocked());
    QPointer<NavigationGate> gate = platformPtr->gate();
    window->toolHost()->shutdown();
    QVERIFY(!gate->isLocked());
    window.reset();
}

// ---------------------------------------------------------------------------

void UiTests::compare_textDiffInlineAndHunkCopy()
{
    const QStringList left = {QStringLiteral("alpha = 1"), QStringLiteral("beta = 200"),
                              QStringLiteral("only_left = true"), QStringLiteral("tail = ok")};
    const QStringList right = {QStringLiteral("alpha = 1"), QStringLiteral("beta = 250"),
                               QStringLiteral("tail = ok"), QStringLiteral("only_right = 9")};

    const cmp::TextDiffResult res = cmp::diffLines(left, right);
    QCOMPARE(res.equalCount, 2);
    QCOMPARE(res.changedCount, 1);
    QCOMPARE(res.leftOnlyCount, 1);
    QCOMPARE(res.rightOnlyCount, 1);
    QCOMPARE(res.hunks.size(), 2);

    // 行内字符差异定位到 "0" vs "5"
    QVERIFY(!res.rows.at(1).leftSpans.isEmpty());
    QVERIFY(!res.rows.at(1).rightSpans.isEmpty());

    // 将第一个差异块从左复制到右
    const QStringList updatedRight = cmp::applyHunkToRight(left, right, res.hunks.at(0));
    QCOMPARE(updatedRight.at(1), QStringLiteral("beta = 200"));
    QCOMPARE(updatedRight.at(2), QStringLiteral("only_left = true"));

    // 忽略空白与大小写
    cmp::TextDiffOptions opt;
    opt.ignoreWhitespace = true;
    opt.ignoreCase = true;
    const cmp::TextDiffResult fuzzy = cmp::diffLines({QStringLiteral("  Key = VAL ")},
                                                     {QStringLiteral("key = val")}, opt);
    QCOMPARE(fuzzy.hunks.size(), 0);

    // 带 .bak 的安全保存
    QTemporaryDir dir;
    const QString fpath = dir.filePath(QStringLiteral("sample.txt"));
    QString bak, err;
    QVERIFY2(cmp::saveTextFileWithBackup(fpath, QStringLiteral("v1\n"), true, &bak, &err), qPrintable(err));
    QVERIFY(bak.isEmpty()); // 首次保存无原文件
    QVERIFY2(cmp::saveTextFileWithBackup(fpath, QStringLiteral("v2\n"), true, &bak, &err), qPrintable(err));
    QVERIFY(!bak.isEmpty() && QFile::exists(bak));
    QString bakText;
    QVERIFY(cmp::loadTextFile(bak, &bakText));
    QCOMPARE(bakText, QStringLiteral("v1\n"));
}

void UiTests::compare_threeWayMergeAndConflictResolve()
{
    const QStringList base = {QStringLiteral("line1"), QStringLiteral("a = 1"),
                              QStringLiteral("b = 2"), QStringLiteral("c = 3")};
    const QStringList left = {QStringLiteral("line1"), QStringLiteral("a = 10"),
                              QStringLiteral("b = 20"), QStringLiteral("c = 3")};
    const QStringList right = {QStringLiteral("line1"), QStringLiteral("a = 99"),
                               QStringLiteral("b = 2"), QStringLiteral("c = 30")};

    cmp::ThreeWayMergeResult res = cmp::mergeThreeWay(base, left, right);
    QCOMPARE(res.conflictCount, 1);        // a = 10 vs a = 99
    QVERIFY(res.autoMergedCount >= 1);     // c = 30 自动合并
    QCOMPARE(res.unresolvedConflictCount(), 1);
    QVERIFY(res.buildMergedText().contains(QStringLiteral("<<<<<<<")));

    for (cmp::MergeChunk &c : res.chunks) {
        if (c.kind == cmp::MergeChunkKind::Conflict)
            c.resolution = cmp::MergeResolution::UseRight;
    }
    QCOMPARE(res.unresolvedConflictCount(), 0);
    const QString merged = res.buildMergedText();
    QVERIFY(merged.contains(QStringLiteral("a = 99")));
    QVERIFY(merged.contains(QStringLiteral("c = 30")));
    QVERIFY(!merged.contains(QStringLiteral("<<<<<<<")));
}

void UiTests::compare_iniSectionKeyDiffAndPreserveComments()
{
    const QString leftIni = QStringLiteral(
        "# 顶部注释\n"
        "[Global]\n"
        "sync_interval = 5 ; 单位秒\n"
        "only_left = 1\n");
    const QString rightIni = QStringLiteral(
        "# 顶部注释\n"
        "[Global]\n"
        "sync_interval = 10 ; 单位秒\n"
        "only_right = 2\n");

    cmp::IniDocument lDoc = cmp::parseIni(leftIni);
    cmp::IniDocument rDoc = cmp::parseIni(rightIni);
    const cmp::IniDiffResult diff = cmp::diffIni(lDoc, rDoc);
    QCOMPARE(diff.changedCount, 1);
    QCOMPARE(diff.leftOnlyCount, 1);
    QCOMPARE(diff.rightOnlyCount, 1);

    // 同步键值并保留原注释
    rDoc.setValue(QStringLiteral("Global"), QStringLiteral("sync_interval"), QStringLiteral("5"));
    const QString serialized = rDoc.serialize();
    QVERIFY(serialized.contains(QStringLiteral("# 顶部注释")));
    QVERIFY(serialized.contains(QStringLiteral("sync_interval = 5 ; 单位秒")));
}

void UiTests::compare_encodingAutoDetectAndHistory()
{
    QTemporaryDir dir;
    const QString chinese = QStringLiteral("# 麒麟变电站配置文件\nnode = 滕王阁一号机\n");

    // 1. GB18030/GBK 写入 + Auto 自动探测读取无乱码
    const QString gbkPath = dir.filePath(QStringLiteral("gbk_conf.ini"));
    QString err;
    QVERIFY2(cmp::saveTextFileWithBackup(gbkPath, chinese, false, nullptr, &err, cmp::TextEncoding::Gb18030),
             qPrintable(err));
    QString loaded;
    cmp::TextEncoding detected = cmp::TextEncoding::Utf8;
    QVERIFY2(cmp::loadTextFile(gbkPath, &loaded, &err, cmp::TextEncoding::Auto, &detected), qPrintable(err));
    QCOMPARE(detected, cmp::TextEncoding::Gb18030);
    QCOMPARE(loaded, chinese);

    // 2. UTF-16 写入 + Auto 自动探测读取
    const QString u16Path = dir.filePath(QStringLiteral("utf16_conf.ini"));
    QVERIFY2(cmp::saveTextFileWithBackup(u16Path, chinese, false, nullptr, &err, cmp::TextEncoding::Utf16),
             qPrintable(err));
    QVERIFY2(cmp::loadTextFile(u16Path, &loaded, &err, cmp::TextEncoding::Auto, &detected), qPrintable(err));
    QCOMPARE(detected, cmp::TextEncoding::Utf16);
    QCOMPARE(loaded, chinese);

    // 3. 历史记录去重、排序与上限截断
    const QString dataDir = dir.path();
    QVERIFY(cmp::recordCompareHistory(dataDir, QStringLiteral("text"), QStringLiteral("/a"), QStringLiteral("/b"), 2));
    QVERIFY(cmp::recordCompareHistory(dataDir, QStringLiteral("text"), QStringLiteral("/c"), QStringLiteral("/d"), 2));
    QVERIFY(cmp::recordCompareHistory(dataDir, QStringLiteral("text"), QStringLiteral("/a"), QStringLiteral("/b"), 2));
    const auto hist = cmp::loadCompareHistory(dataDir, QStringLiteral("text"));
    QCOMPARE(hist.size(), 2);
    QCOMPARE(hist.at(0).leftPath, QStringLiteral("/a"));
    QCOMPARE(hist.at(1).leftPath, QStringLiteral("/c"));

    // 4. 忽略规则解析
    const QStringList pats = cmp::parseIgnorePatterns(QStringLiteral(" .git ; *.bak, build "));
    QCOMPARE(pats, (QStringList{QStringLiteral(".git"), QStringLiteral("*.bak"), QStringLiteral("build")}));
}

void UiTests::compare_folderDiffAndUiWorkflow()
{
    QTemporaryDir dir;
    const QString leftDir = dir.filePath(QStringLiteral("left"));
    const QString rightDir = dir.filePath(QStringLiteral("right"));
    QVERIFY(QDir().mkpath(leftDir + QStringLiteral("/conf")));
    QVERIFY(QDir().mkpath(rightDir + QStringLiteral("/conf")));

    QVERIFY(cmp::saveTextFileWithBackup(leftDir + QStringLiteral("/same.txt"), QStringLiteral("hello\n"), false));
    QVERIFY(cmp::saveTextFileWithBackup(rightDir + QStringLiteral("/same.txt"), QStringLiteral("hello\n"), false));
    QVERIFY(cmp::saveTextFileWithBackup(leftDir + QStringLiteral("/conf/sca_model_conf.ini"),
                                        QStringLiteral("[Global]\nsync = 5\n"), false));
    QVERIFY(cmp::saveTextFileWithBackup(rightDir + QStringLiteral("/conf/sca_model_conf.ini"),
                                        QStringLiteral("[Global]\nsync = 10\n"), false));
    QVERIFY(cmp::saveTextFileWithBackup(leftDir + QStringLiteral("/only_left.txt"), QStringLiteral("L\n"), false));
    QVERIFY(cmp::saveTextFileWithBackup(rightDir + QStringLiteral("/only_right.txt"), QStringLiteral("R\n"), false));
    QVERIFY(cmp::saveTextFileWithBackup(leftDir + QStringLiteral("/ignored.tmp"), QStringLiteral("X\n"), false));

    cmp::FolderCompareOptions opts;
    opts.mode = cmp::FolderCompareMode::ContentSha256;
    opts.ignorePatterns = QStringList{QStringLiteral("*.tmp")};
    const cmp::FolderCompareResult fres = cmp::compareFolders(leftDir, rightDir, opts);
    QCOMPARE(fres.sameCount, 1);
    QCOMPARE(fres.diffCount, 1);
    QCOMPARE(fres.leftOnlyCount, 1);
    QCOMPARE(fres.rightOnlyCount, 1);

    // 通过完整 MainWindow 驱动 CompareTool 四个页面并截取关键状态图
    ToolRegistry registry;
    auto tool = std::make_unique<CompareTool>();
    CompareTool *cmpTool = tool.get();
    QVERIFY(registry.add(std::move(tool)));

    auto platform = std::make_unique<PlatformServices>(DataPaths(dir.path() + QStringLiteral("/data")));
    MainWindow window(std::move(platform), std::move(registry));
    window.resize(1180, 740);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    QVERIFY(cmpTool->folderPage() && cmpTool->textPage() && cmpTool->iniPage() && cmpTool->mergePage());
    cmpTool->folderPage()->setDirectories(leftDir, rightDir);
    cmpTool->folderPage()->setIgnorePatternsText(QStringLiteral(".git;*.bak;*.tmp"));
    QCOMPARE(cmpTool->folderPage()->compareMode(), cmp::FolderCompareMode::ContentMd5);
    cmpTool->folderPage()->compareSyncForTest();
    QCOMPARE(cmpTool->folderPage()->result().entries.size(), 4);
    QCOMPARE(cmpTool->folderPage()->result().md5SameCount, 1);
    QCOMPARE(cmpTool->folderPage()->result().md5DiffCount, 1);
    QVERIFY(!cmpTool->folderPage()->tableWidget()->isColumnHidden(4));
    QVERIFY(!cmpTool->folderPage()->tableWidget()->isColumnHidden(8));
    shot(&window, QStringLiteral("compare-folder-md5"));

    cmpTool->folderPage()->setCompareMode(cmp::FolderCompareMode::SizeAndTime);
    cmpTool->folderPage()->compareSyncForTest();
    QVERIFY(!cmpTool->folderPage()->tableWidget()->isColumnHidden(4));
    QVERIFY(!cmpTool->folderPage()->tableWidget()->isColumnHidden(8));
    shot(&window, QStringLiteral("compare-folder"));

    // 切换树形视图并验证目录节点构建
    cmpTool->folderPage()->setTreeViewMode(true);
    QVERIFY(cmpTool->folderPage()->isTreeViewMode());
    shot(&window, QStringLiteral("compare-folder-tree"));

    // 批量复制到右侧
    QCOMPARE(cmpTool->folderPage()->copyEntriesToRight({1}), 1);

    QVERIFY(window.selectPageById(QStringLiteral("text")));
    cmpTool->textPage()->loadSample();
    QVERIFY(cmpTool->textPage()->diffResult().hunks.size() >= 1);
    QVERIFY(cmpTool->textPage()->findInEditors(QStringLiteral("nuspV2")));
    shot(&window, QStringLiteral("compare-text"));
    QVERIFY(cmpTool->textPage()->copyCurrentHunkToRight());

    QVERIFY(window.selectPageById(QStringLiteral("ini")));
    cmpTool->iniPage()->loadSample();
    QVERIFY(cmpTool->iniPage()->diffResult().changedCount >= 1);
    shot(&window, QStringLiteral("compare-ini"));

    QVERIFY(window.selectPageById(QStringLiteral("merge")));
    cmpTool->mergePage()->loadSample();
    QCOMPARE(cmpTool->mergePage()->mergeResult().unresolvedConflictCount(), 1);
    shot(&window, QStringLiteral("compare-merge"));
    cmpTool->mergePage()->resolveAllConflicts(cmp::MergeResolution::UseLeft);
    QCOMPARE(cmpTool->mergePage()->mergeResult().unresolvedConflictCount(), 0);
}

void UiTests::compare_md5AndSummaryStats()
{
    // 1. 已知 MD5 向量校验（echo "hello" | md5sum）
    const QString expectedHelloMd5 = QStringLiteral("b1946ac92492d2347c6235b4d2611184");
    QCOMPARE(cmp::computeBytesMd5(QByteArrayLiteral("hello\n")), expectedHelloMd5);
    QCOMPARE(cmp::computeTextMd5(QStringLiteral("hello\n"), cmp::TextEncoding::Utf8), expectedHelloMd5);

    QTemporaryDir dir;
    const QString leftDir = dir.filePath(QStringLiteral("l"));
    const QString rightDir = dir.filePath(QStringLiteral("r"));
    QVERIFY(QDir().mkpath(leftDir));
    QVERIFY(QDir().mkpath(rightDir));

    const QString sameL = leftDir + QStringLiteral("/same.txt");
    const QString sameR = rightDir + QStringLiteral("/same.txt");
    const QString diffL = leftDir + QStringLiteral("/diff.txt");
    const QString diffR = rightDir + QStringLiteral("/diff.txt");
    QVERIFY(cmp::saveTextFileWithBackup(sameL, QStringLiteral("hello\n"), false));
    QVERIFY(cmp::saveTextFileWithBackup(sameR, QStringLiteral("hello\n"), false));
    QVERIFY(cmp::saveTextFileWithBackup(diffL, QStringLiteral("v1\n"), false));
    QVERIFY(cmp::saveTextFileWithBackup(diffR, QStringLiteral("v2\n"), false));

    bool md5Ok = false;
    QCOMPARE(cmp::computeFileMd5(sameL, &md5Ok), expectedHelloMd5);
    QVERIFY(md5Ok);

    // 2. 文件夹 ContentMd5 模式填充左右 MD5、统计耗时并在报告中输出 MD5 与一致率
    cmp::FolderCompareOptions opts;
    opts.mode = cmp::FolderCompareMode::ContentMd5;
    const cmp::FolderCompareResult fres = cmp::compareFolders(leftDir, rightDir, opts);
    QCOMPARE(fres.mode, cmp::FolderCompareMode::ContentMd5);
    QCOMPARE(fres.sameCount, 1);
    QCOMPARE(fres.diffCount, 1);
    QCOMPARE(fres.md5SameCount, 1);
    QCOMPARE(fres.md5DiffCount, 1);
    QVERIFY(fres.elapsedMs >= 0);

    bool checkedSame = false;
    bool checkedDiff = false;
    for (const cmp::FolderEntry &e : fres.entries) {
        if (e.relPath == QLatin1String("same.txt")) {
            QCOMPARE(e.leftMd5, expectedHelloMd5);
            QCOMPARE(e.rightMd5, expectedHelloMd5);
            QCOMPARE(e.status, cmp::FolderEntryStatus::Same);
            checkedSame = true;
        } else if (e.relPath == QLatin1String("diff.txt")) {
            QVERIFY(!e.leftMd5.isEmpty() && !e.rightMd5.isEmpty());
            QVERIFY(e.leftMd5 != e.rightMd5);
            QCOMPARE(e.status, cmp::FolderEntryStatus::Different);
            checkedDiff = true;
        }
    }
    QVERIFY(checkedSame && checkedDiff);

    const QString report = cmp::formatFolderDiffReport(leftDir, rightDir, fres);
    QVERIFY(report.contains(expectedHelloMd5));
    QVERIFY(report.contains(QStringLiteral("50.0%")));
    QVERIFY(report.contains(QStringLiteral("MD5 汇总")));

    // 3. 文本对比页与 INI 对比页实时 MD5 一致/不同校验
    ToolRegistry registry;
    auto tool = std::make_unique<CompareTool>();
    CompareTool *cmpTool = tool.get();
    QVERIFY(registry.add(std::move(tool)));
    auto platform = std::make_unique<PlatformServices>(DataPaths(dir.path() + QStringLiteral("/data")));
    MainWindow window(std::move(platform), std::move(registry));
    window.show();

    cmpTool->textPage()->setTexts(QStringLiteral("hello\n"), QStringLiteral("hello\n"));
    QCOMPARE(cmpTool->textPage()->leftMd5(), expectedHelloMd5);
    QCOMPARE(cmpTool->textPage()->rightMd5(), expectedHelloMd5);

    cmpTool->textPage()->setTexts(QStringLiteral("hello\n"), QStringLiteral("world\n"));
    QVERIFY(cmpTool->textPage()->leftMd5() != cmpTool->textPage()->rightMd5());

    // 3b. Beyond Compare 虚拟占位行 1:1 严格对齐与不等长文件上下滚动同步验证
    QStringList unequalL, unequalR;
    for (int i = 1; i <= 50; ++i)
        unequalL.append(QStringLiteral("common_line_%1").arg(i));
    for (int i = 1; i <= 20; ++i)
        unequalR.append(QStringLiteral("common_line_%1").arg(i));
    for (int j = 1; j <= 35; ++j)
        unequalR.append(QStringLiteral("inserted_right_only_%1").arg(j));
    for (int i = 21; i <= 50; ++i)
        unequalR.append(QStringLiteral("common_line_%1").arg(i));
    const QString rawL = unequalL.join(QLatin1Char('\n'));
    const QString rawR = unequalR.join(QLatin1Char('\n'));
    cmpTool->textPage()->setTexts(rawL, rawR);
    QCOMPARE(cmpTool->textPage()->leftVisualBlockCount(), cmpTool->textPage()->rightVisualBlockCount());
    QCOMPARE(cmpTool->textPage()->leftVisualBlockCount(), cmpTool->textPage()->diffResult().rows.size());
    QCOMPARE(cmpTool->textPage()->leftVisualBlockCount(), 85); // 50 + 35 虚拟占位行对齐
    // 验证占位行绝不污染真实文本导出与保存
    QCOMPARE(cmpTool->textPage()->leftText(), rawL);
    QCOMPARE(cmpTool->textPage()->rightText(), rawR);
    // 验证上下滚动到第 65 行后左右垂直滚动值完全一致
    cmpTool->textPage()->scrollBothToRow(65);
    QCOMPARE(cmpTool->textPage()->leftVerticalScrollValue(), cmpTool->textPage()->rightVerticalScrollValue());

    cmpTool->iniPage()->setContents(QStringLiteral("[G]\nk = 1\n"), QStringLiteral("[G]\nk = 1\n"));
    QCOMPARE(cmpTool->iniPage()->leftMd5(), cmpTool->iniPage()->rightMd5());
    cmpTool->iniPage()->setContents(QStringLiteral("[G]\nk = 1\n"), QStringLiteral("[G]\nk = 2\n"));
    QVERIFY(cmpTool->iniPage()->leftMd5() != cmpTool->iniPage()->rightMd5());

    // 4. 文件夹对比示例按钮一键加载与 MD5 统计验证
    cmpTool->folderPage()->loadSample();
    QCOMPARE(cmpTool->folderPage()->result().entries.size(), 5);
    QCOMPARE(cmpTool->folderPage()->result().md5SameCount, 1);
    QCOMPARE(cmpTool->folderPage()->result().md5DiffCount, 2);
}

void UiTests::deploy_engineExecuteAndOverrideVerify()
{
    QTemporaryDir dir;
    dep::DeployPlan plan;
    QString err;
    QVERIFY2(dep::createSampleDeployPlan(dir.path(), &plan, &err), qPrintable(err));
    QCOMPARE(plan.steps.size(), 5); // 5 个顶层大流程（含多文件配置修改与数据库脚本升级）
    QVERIFY(plan.variables.size() >= 2);
    QVERIFY(plan.dbProfiles.size() >= 2);
    const QVector<dep::FlattenedStep> flat = dep::flattenPlanSteps(plan);
    QCOMPARE(flat.size(), 7);       // 展平后 7 个可执行子步骤
    QCOMPARE(flat.at(0).hierarchyNo, QStringLiteral("1.1"));
    QCOMPARE(flat.at(1).hierarchyNo, QStringLiteral("2.1"));
    QCOMPARE(flat.at(2).hierarchyNo, QStringLiteral("2.2"));
    QCOMPARE(flat.at(3).hierarchyNo, QStringLiteral("3.1"));
    QCOMPARE(flat.at(4).hierarchyNo, QStringLiteral("4.1"));
    QCOMPARE(flat.at(5).hierarchyNo, QStringLiteral("4.2"));
    QCOMPARE(flat.at(6).hierarchyNo, QStringLiteral("5.1"));

    // 0. 压缩包结构预检：识别解压后的顶层目录名、子目录与顶层文件名 + 安全清理目录校验
    const dep::ArchiveInspectResult arcInfo = dep::inspectArchiveLayout(flat.at(0).step.sourcePath);
    QVERIFY2(arcInfo.ok, qPrintable(arcInfo.error));
    QCOMPARE(arcInfo.fileCount, 5);
    QCOMPARE(arcInfo.topLevelDirs, (QStringList{QStringLiteral("dirA"), QStringLiteral("dirB")}));
    QVERIFY(arcInfo.allSubDirs.contains(QStringLiteral("dirA/bin")));
    QCOMPARE(arcInfo.topLevelFiles, (QStringList{QStringLiteral("fileA.ini")}));

    QVERIFY(!dep::isSafeCleanableDir(QStringLiteral("/")));
    QVERIFY(!dep::isSafeCleanableDir(QStringLiteral("/usr")));
    QVERIFY(!dep::isSafeCleanableDir(QStringLiteral("/home/nusp")));
    QVERIFY(dep::isSafeCleanableDir(dir.filePath(QStringLiteral("sample_deploy/extracted"))));

    // 验证大包（1500 文件）树形弹窗构建与关键字搜索过滤
    dep::ArchiveInspectResult bigArc;
    bigArc.ok = true;
    bigArc.fileCount = 1500;
    for (int d = 0; d < 30; ++d) {
        const QString dName = QStringLiteral("mod_%1/conf").arg(d);
        bigArc.allSubDirs.append(QStringLiteral("mod_%1").arg(d));
        bigArc.allSubDirs.append(dName);
        for (int f = 0; f < 50; ++f)
            bigArc.allFiles.append(QStringLiteral("%1/item_%2.ini").arg(dName).arg(f));
    }
    ArchiveTreeDialog::Source bigSrc{QStringLiteral("big.tar.gz"), QStringLiteral("${EXTRACT_DIR}"),
                                     QStringLiteral("/tmp/big.tar.gz"), bigArc};
    ArchiveTreeDialog dirDlg(ArchiveTreeDialog::Mode::PickDirectory, {bigSrc});
    dirDlg.setSearchText(QStringLiteral("mod_15"));
    QCOMPARE(dirDlg.visibleLeafCountForTest(), 1);
    ArchiveTreeDialog fileDlg(ArchiveTreeDialog::Mode::PickFile, {bigSrc});
    fileDlg.setSearchText(QStringLiteral("mod_15/conf/item_9.ini"));
    QCOMPARE(fileDlg.visibleLeafCountForTest(), 1);

    // 1. 执行前预检应无告警，且多层树形 JSON 持久化往返一致
    QVERIFY(dep::preflightCheck(plan).isEmpty());
    QVERIFY2(dep::saveDeployPlans(dir.path(), {plan}, &err), qPrintable(err));
    const QVector<dep::DeployPlan> loaded = dep::loadDeployPlans(dir.path());
    QCOMPARE(loaded.size(), 1);
    QCOMPARE(loaded.first().steps.size(), 5);
    QCOMPARE(dep::countPlanLeafSteps(loaded.first()), 7);

    // 2. 按顺序执行全部 7 个子步骤（含覆盖前自动备份、环境变量替换与 SQLite 示例 SQL）
    const QString backupDir = dir.filePath(QStringLiteral("bak"));
    for (const dep::FlattenedStep &fs : flat) {
        const QString lastExtract = dep::findExtractDirBeforeStep(plan, fs.flatIndex);
        const dep::StepExecutionRecord rec = dep::executeStep(
            fs.step, fs.flatIndex, lastExtract, backupDir, {}, {},
            fs.hierarchyNo, fs.groupPath, fs.topGroupName, fs.effectiveEnabled,
            plan.variables, plan.dbProfiles);
        QCOMPARE(rec.state, dep::StepRunState::Success);
    }

    // 验证 worker.sh 可执行权限保留
    const QString workerPath = dir.filePath(QStringLiteral("sample_deploy/target/var/bin/worker.sh"));
    QVERIFY(QFileInfo(workerPath).isExecutable());

    // 3. 全量校验（Last-Writer-Wins 覆盖推演 + 跨文件共享变量一致性 + SQL 断言校验）
    const dep::VerifyResult full = dep::verifyFullPlan(plan);
    QCOMPARE(full.mismatchCount, 0);
    QCOMPARE(full.missingCount, 0);
    QCOMPARE(full.errorCount, 0);
    QCOMPARE(full.overriddenCount, 3);
    QVERIFY(full.passCount >= 11);

    // 4. 单步校验步骤 2（dirA）：app.conf 已被步骤 3 覆盖，应明确提示“覆盖”
    const dep::VerifyResult single = dep::verifySingleStep(plan, 1);
    QCOMPARE(single.mismatchCount, 1);
    bool sawOverrideHint = false;
    for (const dep::VerifyItem &it : single.items) {
        if (it.status == dep::VerifyItemStatus::Mismatch && it.detail.contains(QStringLiteral("覆盖")))
            sawOverrideHint = true;
    }
    QVERIFY(sawOverrideHint);

    // 5. 篡改目标文件后全量校验应立刻捕获配置项/MD5 不一致
    const QString fileAPath = dir.filePath(QStringLiteral("sample_deploy/target/files/fileA.ini"));
    QFile tamper(fileAPath);
    QVERIFY(tamper.open(QIODevice::WriteOnly | QIODevice::Truncate));
    tamper.write("tampered\n");
    tamper.close();

    const dep::VerifyResult afterTamper = dep::verifyFullPlan(plan);
    QVERIFY(afterTamper.mismatchCount + afterTamper.missingCount >= 1);
    const QString report = dep::formatVerifyReport(plan, afterTamper);
    QVERIFY(report.contains(QStringLiteral("平台部署结果校验报告")));
    QVERIFY(report.contains(QStringLiteral("已被覆盖")));
}

void UiTests::deploy_largeArchivePipeNoDeadlock()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString stage = dir.filePath(QStringLiteral("big_stage"));
    QDir root(stage);
    for (int d = 0; d < 26; ++d) {
        const QString sub = QStringLiteral("pkg_root/module_%1/subdir_payload").arg(d, 2, 10, QLatin1Char('0'));
        QVERIFY(root.mkpath(sub));
        for (int f = 0; f < 100; ++f) {
            QFile file(root.filePath(QStringLiteral("%1/component_entry_%2.dat").arg(sub).arg(f, 3, 10, QLatin1Char('0'))));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("x");
            file.close();
        }
    }

    const QString archivePath = dir.filePath(QStringLiteral("large_2600.tar.gz"));
    QProcess tar;
    tar.start(QStringLiteral("tar"), {QStringLiteral("-czf"), archivePath, QStringLiteral("-C"), stage, QStringLiteral("pkg_root")});
    QVERIFY(tar.waitForFinished(30000));
    QCOMPARE(tar.exitCode(), 0);

    // 未扫描前缓存不应命中
    dep::ArchiveInspectResult cached;
    QVERIFY(!dep::tryGetCachedArchiveLayout(archivePath, &cached));

    // > 2600 文件 stdout 远超 64KB Linux 管道缓冲，验证不会死锁
    const dep::ArchiveInspectResult res = dep::inspectArchiveLayout(archivePath);
    QVERIFY2(res.ok, qPrintable(res.error));
    QCOMPARE(res.fileCount, 2600);
    QCOMPARE(res.topLevelDirs, QStringList{QStringLiteral("pkg_root")});

    // 扫描完成后应立即命中内存缓存
    QVERIFY(dep::tryGetCachedArchiveLayout(archivePath, &cached));
    QCOMPARE(cached.fileCount, 2600);
}

void UiTests::deploy_rollbackErrorPolicyAndHighDensityUi()
{
    // 1. 默认目录拷贝方式为“连同源目录名一起拷贝”
    dep::DeployStep defStep;
    QCOMPARE(defStep.dirCopyMode, dep::DirCopyMode::IncludeSelf);
    QCOMPARE(defStep.errorPolicy, dep::StepErrorPolicy::StopOnError);

    // 2. 事务级多步覆盖回退（LIFO）：原 v0 -> 步骤1写 v1 -> 步骤2写 v2 + 新增 extra.dat
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString src1 = dir.filePath(QStringLiteral("src1"));
    const QString src2 = dir.filePath(QStringLiteral("src2"));
    const QString dst = dir.filePath(QStringLiteral("dst"));
    const QString bak = dir.filePath(QStringLiteral("bak"));
    QVERIFY(QDir().mkpath(src1) && QDir().mkpath(src2) && QDir().mkpath(dst));

    auto writeTxt = [](const QString &p, const QByteArray &c) {
        QFile f(p);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(c);
        f.close();
    };
    auto readTxt = [](const QString &p) -> QByteArray {
        QFile f(p);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    };

    const QString targetConf = QDir(dst).filePath(QStringLiteral("app.conf"));
    const QString targetExtra = QDir(dst).filePath(QStringLiteral("extra.dat"));
    writeTxt(targetConf, "v0");
    writeTxt(QDir(src1).filePath(QStringLiteral("app.conf")), "v1");
    writeTxt(QDir(src2).filePath(QStringLiteral("app.conf")), "v2");
    writeTxt(QDir(src2).filePath(QStringLiteral("extra.dat")), "new_file");

    dep::DeployStep s1;
    s1.id = QStringLiteral("s1");
    s1.name = QStringLiteral("覆盖为 v1");
    s1.type = dep::StepType::CopyDirectory;
    s1.dirCopyMode = dep::DirCopyMode::MergeContents;
    s1.sourcePath = src1;
    s1.targetPath = dst;

    dep::DeployStep s2;
    s2.id = QStringLiteral("s2");
    s2.name = QStringLiteral("覆盖为 v2 并新增文件");
    s2.type = dep::StepType::CopyDirectory;
    s2.dirCopyMode = dep::DirCopyMode::MergeContents;
    s2.sourcePath = src2;
    s2.targetPath = dst;

    dep::StepExecutionRecord r1 = dep::executeStep(s1, 0, QString(), bak);
    QCOMPARE(r1.state, dep::StepRunState::Success);
    QCOMPARE(readTxt(targetConf), QByteArray("v1"));

    dep::StepExecutionRecord r2 = dep::executeStep(s2, 1, QString(), bak);
    QCOMPARE(r2.state, dep::StepRunState::Success);
    QCOMPARE(readTxt(targetConf), QByteArray("v2"));
    QVERIFY(QFileInfo::exists(targetExtra));

    // 单步回退步骤 2：恢复为 v1 且删除新增的 extra.dat
    QVERIFY(dep::rollbackStep(&r2));
    QCOMPARE(r2.state, dep::StepRunState::RolledBack);
    QCOMPARE(readTxt(targetConf), QByteArray("v1"));
    QVERIFY(!QFileInfo::exists(targetExtra));

    // 再回退步骤 1：恢复为最初的 v0
    QVERIFY(dep::rollbackStep(&r1));
    QCOMPARE(r1.state, dep::StepRunState::RolledBack);
    QCOMPARE(readTxt(targetConf), QByteArray("v0"));

    // 3. 遇错跳过策略验证：步骤1源路径不存在但设 SkipOnError，步骤2应继续执行成功
    dep::DeployPlan plan;
    plan.id = QStringLiteral("err-policy-test");
    plan.name = QStringLiteral("遇错策略测试");
    plan.stopOnError = true;
    plan.autoBackup = true;

    dep::DeployStep badStep;
    badStep.id = QStringLiteral("bad");
    badStep.name = QStringLiteral("必定失败步骤");
    badStep.type = dep::StepType::CopyFile;
    badStep.sourcePath = dir.filePath(QStringLiteral("no_such_file.bin"));
    badStep.targetPath = dst + QLatin1Char('/');
    badStep.errorPolicy = dep::StepErrorPolicy::SkipOnError;

    plan.steps = {badStep, s1};
    PlatformServices platform(DataPaths(dir.path() + QStringLiteral("/pdata")));
    DeployExecutePage execPage(ToolServices(&platform, QStringLiteral("deploy")));
    execPage.setPlans({plan}, 0);
    execPage.executeFullSyncForTest();
    QCOMPARE(execPage.records().size(), 2);
    QCOMPARE(execPage.records().at(0).state, dep::StepRunState::Failed);
    QCOMPARE(execPage.records().at(1).state, dep::StepRunState::Success);
    QCOMPARE(readTxt(targetConf), QByteArray("v1"));
    QVERIFY(execPage.rollbackAllSyncForTest());
    QCOMPARE(execPage.records().at(1).state, dep::StepRunState::RolledBack);
    QCOMPARE(readTxt(targetConf), QByteArray("v0"));

    // 4. 高密度流程图 60 步紧凑排版 + 全部折叠/展开 + 冻结列树表交互模式
    dep::DeployPlan bigPlan;
    bigPlan.id = QStringLiteral("big-60");
    bigPlan.name = QStringLiteral("60步大规模方案");
    for (int g = 0; g < 3; ++g) {
        dep::DeployStep grp;
        grp.id = QStringLiteral("g%1").arg(g);
        grp.name = QStringLiteral("大流程 %1").arg(g + 1);
        grp.type = dep::StepType::Group;
        for (int k = 0; k < 20; ++k) {
            dep::DeployStep st;
            st.id = QStringLiteral("s_%1_%2").arg(g).arg(k);
            st.name = QStringLiteral("步骤 %1-%2").arg(g + 1).arg(k + 1);
            st.type = dep::StepType::CopyDirectory;
            grp.children.append(st);
        }
        bigPlan.steps.append(grp);
    }
    DeployFlowWidget flow;
    flow.resize(960, 400);
    flow.setPlanAndRecords(bigPlan, {});
    QVERIFY(flow.isCompactMode());
    const int expandedH = flow.sizeHint().height();
    flow.collapseAllGroups();
    QCOMPARE(flow.collapsedGroupCount(), 3);
    const int collapsedH = flow.sizeHint().height();
    QVERIFY(collapsedH < expandedH);
    flow.expandAllGroups();
    QCOMPARE(flow.collapsedGroupCount(), 0);

    FrozenColumnTreeWidget tree(2);
    tree.setHeaderLabels({QStringLiteral("A"), QStringLiteral("B"), QStringLiteral("C"), QStringLiteral("D")});
    tree.syncFrozenColumns();
    QCOMPARE(tree.frozenColumnCount(), 2);
    for (int c = 0; c < 4; ++c)
        QCOMPARE(tree.header()->sectionResizeMode(c), QHeaderView::Interactive);
}

void UiTests::deploy_attributeCopyFrozenTableAndSampleRevert()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    // 1. POSIX 全属性拷贝验证（权限位 + 修改时间 mtime 精确保留）
    const QString srcFile = dir.filePath(QStringLiteral("attr_src.sh"));
    const QString dstDir = dir.filePath(QStringLiteral("attr_dst"));
    QVERIFY(QDir().mkpath(dstDir));
    {
        QFile f(srcFile);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("#!/bin/sh\necho hi\n");
        f.close();
        QFile::setPermissions(srcFile,
                              QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner
                                  | QFileDevice::ReadGroup | QFileDevice::ExeGroup);
        // 设置特定历史修改时间 2024-05-01 12:34:56 UTC
        QVERIFY(f.open(QIODevice::ReadWrite));
        f.setFileTime(QDateTime::fromSecsSinceEpoch(1714566896, Qt::UTC), QFileDevice::FileModificationTime);
        f.close();
    }
    const QFileInfo srcFi(srcFile);

    dep::DeployStep copyStep;
    copyStep.id = QStringLiteral("attr1");
    copyStep.name = QStringLiteral("属性拷贝测试");
    copyStep.type = dep::StepType::CopyFile;
    copyStep.sourcePath = srcFile;
    copyStep.targetPath = dstDir + QLatin1Char('/');
    const dep::StepExecutionRecord rec = dep::executeStep(copyStep, 0, QString(), QString());
    QCOMPARE(rec.state, dep::StepRunState::Success);

    const QFileInfo dstFi(QDir(dstDir).filePath(QStringLiteral("attr_src.sh")));
    QVERIFY(dstFi.exists());
    QVERIFY(dstFi.isExecutable());
    QCOMPARE(dstFi.lastModified().toSecsSinceEpoch(), srcFi.lastModified().toSecsSinceEpoch());

    // 2. FrozenColumnTableWidget 全列可调宽 + 冻结列编辑能力同步验证
    FrozenColumnTableWidget ft(2);
    ui::configureDataTable(&ft, {QStringLiteral("C0"), QStringLiteral("C1"), QStringLiteral("C2"), QStringLiteral("C3")});
    ft.setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    ft.syncFrozenColumns();
    QCOMPARE(ft.frozenColumnCount(), 2);
    QCOMPARE(ft.frozenView()->editTriggers(), ft.editTriggers());
    for (int c = 0; c < 4; ++c)
        QCOMPARE(ft.horizontalHeader()->sectionResizeMode(c), QHeaderView::Interactive);

    // 3. 全模块“示例”与“示例回退”验证
    PlatformServices platform(DataPaths(dir.path() + QStringLiteral("/pdata")));
    ToolServices cmpSvc(&platform, QStringLiteral("compare"));
    ToolServices depSvc(&platform, QStringLiteral("deploy"));

    TextComparePage textPage(cmpSvc);
    textPage.setTexts(QStringLiteral("orig_L"), QStringLiteral("orig_R"));
    textPage.loadSample();
    QVERIFY(textPage.leftText().contains(QStringLiteral("nuspV2-wk1")));
    textPage.revertSample();
    QCOMPARE(textPage.leftText(), QStringLiteral("orig_L"));
    QCOMPARE(textPage.rightText(), QStringLiteral("orig_R"));

    IniComparePage iniPage(cmpSvc);
    iniPage.setContents(QStringLiteral("[A]\nk=1\n"), QStringLiteral("[A]\nk=2\n"));
    iniPage.loadSample();
    QVERIFY(iniPage.leftDocument().serialize().contains(QStringLiteral("sca_obj")));
    iniPage.revertSample();
    QVERIFY(iniPage.leftDocument().serialize().contains(QStringLiteral("k=1")));

    ThreeWayMergePage mergePage(cmpSvc);
    mergePage.setInputs(QStringLiteral("b0"), QStringLiteral("l0"), QStringLiteral("r0"));
    mergePage.loadSample();
    QVERIFY(mergePage.mergedText().contains(QStringLiteral("Global")));
    mergePage.revertSample();
    QVERIFY(!mergePage.mergedText().contains(QStringLiteral("Global")));

    FolderComparePage folderPage(cmpSvc);
    folderPage.loadSample();
    QVERIFY(!folderPage.result().entries.isEmpty());
    folderPage.revertSample();
    QVERIFY(folderPage.result().entries.isEmpty());

    DeployConfigPage deployCfg(depSvc);
    const int beforePlans = deployCfg.plans().size();
    QVERIFY(deployCfg.loadSamplePlan());
    QCOMPARE(deployCfg.plans().size(), beforePlans + 1);
    QVERIFY(deployCfg.revertSamplePlan());
    QCOMPARE(deployCfg.plans().size(), beforePlans);
}

void UiTests::deploy_copyPasteMoveDirAndRunAsSecurity()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    // 1. 大流程与子流程复制粘贴（含递归重新分配唯一 id）
    PlatformServices platform(DataPaths(dir.path() + QStringLiteral("/pdata")));
    DeployConfigPage cfg(ToolServices(&platform, QStringLiteral("deploy")));
    QVERIFY(cfg.loadSamplePlan());
    const int beforeTopGroups = cfg.plans().at(cfg.currentPlanIndex()).steps.size();
    const int beforeLeaves = dep::countPlanLeafSteps(cfg.plans().at(cfg.currentPlanIndex()));
    QVERIFY(cfg.copySelectedStep());
    QVERIFY(cfg.pasteStep());
    const dep::DeployPlan &afterPlan = cfg.plans().at(cfg.currentPlanIndex());
    QCOMPARE(afterPlan.steps.size(), beforeTopGroups + 1);
    QVERIFY(dep::countPlanLeafSteps(afterPlan) > beforeLeaves);
    QVERIFY(afterPlan.steps.at(0).id != afterPlan.steps.at(1).id);
    QVERIFY(afterPlan.steps.at(1).name.contains(QStringLiteral("副本")));

    // 2. 目录迁移 (MoveDirectory / mv) 与原子回退
    const QString mvSrc = dir.filePath(QStringLiteral("mv_origin/pkg_a"));
    const QString mvDstParent = dir.filePath(QStringLiteral("mv_target"));
    QVERIFY(QDir().mkpath(mvSrc) && QDir().mkpath(mvDstParent));
    {
        QFile f(QDir(mvSrc).filePath(QStringLiteral("data.txt")));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("moved_payload");
        f.close();
    }
    dep::DeployStep mvStep;
    mvStep.id = QStringLiteral("mv1");
    mvStep.name = QStringLiteral("迁移目录 pkg_a");
    mvStep.type = dep::StepType::MoveDirectory;
    mvStep.dirCopyMode = dep::DirCopyMode::IncludeSelf;
    mvStep.sourcePath = mvSrc;
    mvStep.targetPath = mvDstParent;

    dep::StepExecutionRecord mvRec = dep::executeStep(mvStep, 0, QString(), QString());
    QCOMPARE(mvRec.state, dep::StepRunState::Success);
    const QString movedDir = QDir(mvDstParent).filePath(QStringLiteral("pkg_a"));
    QVERIFY(!QDir(mvSrc).exists());
    QVERIFY(QFileInfo::exists(QDir(movedDir).filePath(QStringLiteral("data.txt"))));
    QVERIFY(mvRec.canRollback());

    // 回退迁移：目录精准移回原路径
    QVERIFY(dep::rollbackStep(&mvRec));
    QCOMPARE(mvRec.state, dep::StepRunState::RolledBack);
    QVERIFY(QFileInfo::exists(QDir(mvSrc).filePath(QStringLiteral("data.txt"))));
    QVERIFY(!QDir(movedDir).exists());

    // 3. 指定用户持久化与密码绝不落盘安全校验
    dep::DeployPlan secPlan;
    secPlan.id = QStringLiteral("sec-1");
    secPlan.name = QStringLiteral("安全持久化测试");
    dep::DeployStep rootStep;
    rootStep.id = QStringLiteral("r1");
    rootStep.name = QStringLiteral("以 root 拷贝");
    rootStep.type = dep::StepType::CopyFile;
    rootStep.runAsUser = QStringLiteral("root");
    rootStep.runAsPassword = QStringLiteral("TopSecret_NeverWriteToDisk!");
    secPlan.steps = {rootStep};

    const QString secDataDir = dir.filePath(QStringLiteral("sec_data"));
    QVERIFY(dep::saveDeployPlans(secDataDir, {secPlan}));
    QFile jsonFile(QDir(secDataDir).filePath(QStringLiteral("deploy/plans.json")));
    QVERIFY(jsonFile.open(QIODevice::ReadOnly));
    const QByteArray rawJson = jsonFile.readAll();
    QVERIFY(rawJson.contains("\"runAsUser\": \"root\""));
    QVERIFY(!rawJson.contains("TopSecret_NeverWriteToDisk"));

    const QVector<dep::DeployPlan> reloaded = dep::loadDeployPlans(secDataDir);
    QCOMPARE(reloaded.size(), 1);
    QCOMPARE(reloaded.at(0).steps.at(0).runAsUser, QStringLiteral("root"));
    QVERIFY(reloaded.at(0).steps.at(0).runAsPassword.isEmpty());

    // 4. 新建目录 (CreateDirectory / mkdir -p) 幂等创建、预检免源路径与精准回退
    const QString existingBase = dir.filePath(QStringLiteral("mkdir_base"));
    QVERIFY(QDir().mkpath(existingBase));
    const QString nestedNew = QDir(existingBase).filePath(QStringLiteral("lvl1/lvl2/logs"));

    dep::DeployStep mkStep;
    mkStep.id = QStringLiteral("mk1");
    mkStep.name = QStringLiteral("新建日志目录");
    mkStep.type = dep::StepType::CreateDirectory;
    mkStep.targetPath = nestedNew;

    dep::DeployPlan mkPlan;
    mkPlan.id = QStringLiteral("mk-plan");
    mkPlan.name = QStringLiteral("新建目录测试");
    mkPlan.steps = {mkStep};
    QVERIFY(dep::preflightCheck(mkPlan).isEmpty());

    dep::StepExecutionRecord mkRec = dep::executeStep(mkStep, 0, QString(), QString());
    QCOMPARE(mkRec.state, dep::StepRunState::Success);
    QVERIFY(QFileInfo(nestedNew).isDir());
    QCOMPARE(mkRec.createdDirs.size(), 3); // lvl1, lvl1/lvl2, lvl1/lvl2/logs（不含原有 mkdir_base）

    // 幂等再执行一次：成功且不重复记录回退
    const dep::StepExecutionRecord mkRec2 = dep::executeStep(mkStep, 0, QString(), QString());
    QCOMPARE(mkRec2.state, dep::StepRunState::Success);
    QVERIFY(mkRec2.createdDirs.isEmpty());

    // 回退第一次新建：移除 lvl1/lvl2/logs、lvl1/lvl2、lvl1，保留原有 mkdir_base
    QVERIFY(dep::rollbackStep(&mkRec));
    QCOMPARE(mkRec.state, dep::StepRunState::RolledBack);
    QVERIFY(!QDir(QDir(existingBase).filePath(QStringLiteral("lvl1"))).exists());
    QVERIFY(QDir(existingBase).exists());
}

void UiTests::deploy_modifyConfigAndPlanVariables()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    const QString iniPath = dir.filePath(QStringLiteral("service.ini"));
    const QByteArray origIni =
        "# 保留头部注释\n"
        "[Node]\n"
        "host = 127.0.0.1\n"
        "; 行内注释保留\n"
        "port = 9000\n"
        "obsolete = old_val\n"
        "\n"
        "[Log]\n"
        "level = INFO\n";
    {
        QFile f(iniPath);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(origIni);
        f.close();
    }

    // 1. 环境变量展开 + 从原文件读取键清单
    const QVector<dep::PlanVariable> vars = {
        {QStringLiteral("NODE_IP"), QStringLiteral("10.20.30.40"), QStringLiteral("节点 IP")},
        {QStringLiteral("SVC_PORT"), QStringLiteral("8443"), QStringLiteral("端口")},
    };
    QCOMPARE(dep::expandPlanVariables(QStringLiteral("http://${NODE_IP}:${SVC_PORT}/api"), QString(), vars),
             QStringLiteral("http://10.20.30.40:8443/api"));

    const QVector<dep::ConfigKeyEntry> keys = dep::inspectConfigFileKeys(iniPath);
    QCOMPARE(keys.size(), 4);
    QCOMPARE(keys.at(0).section, QStringLiteral("Node"));
    QCOMPARE(keys.at(0).key, QStringLiteral("host"));
    QCOMPARE(keys.at(0).currentValue, QStringLiteral("127.0.0.1"));

    // 2. 构造结构化配置修改规则（更新已有键 + 新增键 + 删除键 + 文本替换）
    dep::DeployStep cfgStep;
    cfgStep.id = QStringLiteral("cfg1");
    cfgStep.name = QStringLiteral("修改服务参数");
    cfgStep.type = dep::StepType::ModifyConfig;
    cfgStep.targetPath = iniPath;

    dep::ConfigModifyRule r1;
    r1.format = dep::ConfigFileFormat::Ini;
    r1.section = QStringLiteral("Node");
    r1.key = QStringLiteral("host");
    r1.value = QStringLiteral("${NODE_IP}");
    r1.action = dep::ConfigModifyAction::SetOrAdd;

    dep::ConfigModifyRule r2;
    r2.format = dep::ConfigFileFormat::Ini;
    r2.section = QStringLiteral("Node");
    r2.key = QStringLiteral("port");
    r2.value = QStringLiteral("${SVC_PORT}");
    r2.action = dep::ConfigModifyAction::UpdateOnly;

    dep::ConfigModifyRule r3;
    r3.format = dep::ConfigFileFormat::Ini;
    r3.section = QStringLiteral("Node");
    r3.key = QStringLiteral("obsolete");
    r3.action = dep::ConfigModifyAction::DeleteKey;

    dep::ConfigModifyRule r4;
    r4.format = dep::ConfigFileFormat::Ini;
    r4.section = QStringLiteral("Log");
    r4.key = QStringLiteral("max_mb");
    r4.value = QStringLiteral("256");
    r4.action = dep::ConfigModifyAction::SetOrAdd;

    dep::ConfigModifyRule r5;
    r5.format = dep::ConfigFileFormat::TextReplace;
    r5.section = QStringLiteral("level = INFO");
    r5.value = QStringLiteral("level = WARN");

    cfgStep.configRules = {r1, r2, r3, r4, r5};

    // 3. Diff 预览校验：不落盘，保留注释，准确计算变更
    const dep::ConfigPreviewResult prev = dep::previewConfigModification(iniPath, cfgStep.configRules, QString(), vars);
    QVERIFY2(prev.ok, qPrintable(prev.error));
    QCOMPARE(prev.appliedRuleCount, 5);
    QVERIFY(prev.afterText.contains(QStringLiteral("# 保留头部注释")));
    QVERIFY(prev.afterText.contains(QStringLiteral("; 行内注释保留")));
    QVERIFY(prev.afterText.contains(QStringLiteral("host = 10.20.30.40")));
    QVERIFY(prev.afterText.contains(QStringLiteral("port = 8443")));
    QVERIFY(!prev.afterText.contains(QStringLiteral("obsolete")));
    QVERIFY(prev.afterText.contains(QStringLiteral("max_mb=256")));
    QVERIFY(prev.afterText.contains(QStringLiteral("level = WARN")));

    // 4. 方案 JSON 持久化往返（variables + configRules）
    dep::DeployPlan plan;
    plan.id = QStringLiteral("cfg-plan");
    plan.name = QStringLiteral("配置修改专项测试");
    plan.variables = vars;
    plan.steps = {cfgStep};
    QVERIFY(dep::preflightCheck(plan).isEmpty());

    const QString dataDir = dir.filePath(QStringLiteral("cfg_data"));
    QVERIFY(dep::saveDeployPlans(dataDir, {plan}));
    const QVector<dep::DeployPlan> loaded = dep::loadDeployPlans(dataDir);
    QCOMPARE(loaded.size(), 1);
    QCOMPARE(loaded.first().variables.size(), 2);
    QCOMPARE(loaded.first().steps.first().configRules.size(), 5);

    // 5. 执行配置修改 + 逐项结果校验 + 篡改捕获 + 事务回退字节级还原
    const QString bakDir = dir.filePath(QStringLiteral("cfg_bak"));
    dep::StepExecutionRecord rec = dep::executeStep(
        cfgStep, 0, QString(), bakDir, {}, {}, QStringLiteral("1"), QString(), QString(), true, vars);
    QCOMPARE(rec.state, dep::StepRunState::Success);
    QVERIFY(rec.canRollback());

    const dep::VerifyResult vrOk = dep::verifyFullPlan(plan);
    QCOMPARE(vrOk.mismatchCount, 0);
    QCOMPARE(vrOk.missingCount, 0);
    QCOMPARE(vrOk.passCount, 5);

    // 回退后文件内容应与原始字节完全一致
    QVERIFY(dep::rollbackStep(&rec));
    QCOMPARE(rec.state, dep::StepRunState::RolledBack);
    QFile fCheck(iniPath);
    QVERIFY(fCheck.open(QIODevice::ReadOnly));
    QCOMPARE(fCheck.readAll(), origIni);

    // 6. /etc/hosts (IP<TAB>主机名) 读取、修改、新增附带注释、独立插入注释行、校验与回退
    const QString hostsPath = dir.filePath(QStringLiteral("hosts"));
    const QByteArray origHosts =
        "127.0.0.1\tlocalhost\n"
        "10.0.0.1\tklmy1-old\t# 原备注\n";
    {
        QFile hf(hostsPath);
        QVERIFY(hf.open(QIODevice::WriteOnly | QIODevice::Truncate));
        hf.write(origHosts);
        hf.close();
    }
    const QVector<dep::ConfigKeyEntry> hostEntries = dep::inspectConfigFileKeys(hostsPath);
    QCOMPARE(hostEntries.size(), 2);
    QCOMPARE(hostEntries.at(1).section, QStringLiteral("hosts"));
    QCOMPARE(hostEntries.at(1).key, QStringLiteral("klmy1-old"));
    QCOMPARE(hostEntries.at(1).currentValue, QStringLiteral("10.0.0.1"));

    dep::ConfigModifyRule h1;
    h1.format = dep::ConfigFileFormat::HostsMapping;
    h1.action = dep::ConfigModifyAction::InsertComment;
    h1.value = QStringLiteral("平台核心集群节点映射");

    dep::ConfigModifyRule h2;
    h2.format = dep::ConfigFileFormat::HostsMapping;
    h2.action = dep::ConfigModifyAction::SetOrAdd;
    h2.key = QStringLiteral("klmy1-old");
    h2.value = QStringLiteral("${NODE_IP}");

    dep::ConfigModifyRule h3;
    h3.format = dep::ConfigFileFormat::HostsMapping;
    h3.action = dep::ConfigModifyAction::SetOrAdd;
    h3.key = QStringLiteral("klmy1-new");
    h3.value = QStringLiteral("${NODE_IP}");
    h3.comment = QStringLiteral("新增备节点");

    dep::DeployStep hostsStep;
    hostsStep.id = QStringLiteral("hosts1");
    hostsStep.name = QStringLiteral("修改 /etc/hosts 映射");
    hostsStep.type = dep::StepType::ModifyConfig;
    hostsStep.targetPath = hostsPath;
    hostsStep.configRules = {h1, h2, h3};

    dep::DeployPlan hostsPlan;
    hostsPlan.id = QStringLiteral("hosts-plan");
    hostsPlan.name = QStringLiteral("Hosts修改测试");
    hostsPlan.variables = vars;
    hostsPlan.steps = {hostsStep};
    QVERIFY(dep::preflightCheck(hostsPlan).isEmpty());

    const dep::ConfigPreviewResult hPrev = dep::previewConfigModification(hostsPath, hostsStep.configRules, QString(), vars);
    QVERIFY2(hPrev.ok, qPrintable(hPrev.error));
    QVERIFY(hPrev.afterText.contains(QStringLiteral("# 平台核心集群节点映射")));
    QVERIFY(hPrev.afterText.contains(QStringLiteral("10.20.30.40\tklmy1-old")));
    QVERIFY(hPrev.afterText.contains(QStringLiteral("# 新增备节点\n10.20.30.40\tklmy1-new")));

    dep::StepExecutionRecord hRec = dep::executeStep(
        hostsStep, 0, QString(), bakDir, {}, {}, QStringLiteral("1"), QString(), QString(), true, vars);
    QCOMPARE(hRec.state, dep::StepRunState::Success);

    const dep::VerifyResult hVerify = dep::verifyFullPlan(hostsPlan);
    QCOMPARE(hVerify.mismatchCount, 0);
    QCOMPARE(hVerify.missingCount, 0);
    QCOMPARE(hVerify.passCount, 3);

    // 表单弹窗渲染与截图核验
    ConfigRulesDialog rulesDlg(hostsPath, hostsStep.configRules, QString(), vars);
    rulesDlg.show();
    QVERIFY(QTest::qWaitForWindowExposed(&rulesDlg));
    shot(&rulesDlg, QStringLiteral("deploy-config-rules-dialog"));
    rulesDlg.close();

    QVERIFY(dep::rollbackStep(&hRec));
    QFile hCheck(hostsPath);
    QVERIFY(hCheck.open(QIODevice::ReadOnly));
    QCOMPARE(hCheck.readAll(), origHosts);

    // 7. 特权文件（如 /etc/hosts，属主 root）预检自动预警与指定 root 后放行校验
    if (QFileInfo::exists(QStringLiteral("/etc/hosts")) && !dep::isFileWritableByCurrentUser(QStringLiteral("/etc/hosts"))) {
        QCOMPARE(dep::fileOwnerName(QStringLiteral("/etc/hosts")), QStringLiteral("root"));
        dep::DeployStep etcHostsStep = hostsStep;
        etcHostsStep.targetPath = QStringLiteral("/etc/hosts");
        etcHostsStep.runAsUser.clear();
        dep::DeployPlan etcPlan = hostsPlan;
        etcPlan.steps = {etcHostsStep};
        const QStringList permIssues = dep::preflightCheck(etcPlan);
        QVERIFY(!permIssues.isEmpty());
        QVERIFY(permIssues.first().contains(QStringLiteral("无写权限")));

        // 指定执行用户为 root 后，预检不再报无写权限告警
        etcPlan.steps[0].runAsUser = QStringLiteral("root");
        QVERIFY(dep::preflightCheck(etcPlan).isEmpty());
    }

    // 8. GB18030 / GBK 与 UTF-8 BOM 编解码、保编码读写、校验与回退测试
    const QString gbkPath = dir.filePath(QStringLiteral("gbk_app.ini"));
    const QString gbkOrigText = QStringLiteral("# 中文GBK注释\n[节点]\n名称 = 旧节点\n");
    const QByteArray gbkOrigBytes = dep::encodeTextWithEncoding(gbkOrigText, QStringLiteral("GB18030"));
    QVERIFY(gbkOrigBytes != gbkOrigText.toUtf8()); // 确认确实为 GB18030 字节而非 UTF-8
    {
        QFile gf(gbkPath);
        QVERIFY(gf.open(QIODevice::WriteOnly | QIODevice::Truncate));
        gf.write(gbkOrigBytes);
        gf.close();
    }
    const QVector<dep::ConfigKeyEntry> gbkKeys = dep::inspectConfigFileKeys(gbkPath);
    QCOMPARE(gbkKeys.size(), 1);
    QCOMPARE(gbkKeys.first().section, QStringLiteral("节点"));
    QCOMPARE(gbkKeys.first().key, QStringLiteral("名称"));
    QCOMPARE(gbkKeys.first().currentValue, QStringLiteral("旧节点"));

    dep::ConfigModifyRule gbkRule;
    gbkRule.format = dep::ConfigFileFormat::Ini;
    gbkRule.action = dep::ConfigModifyAction::SetOrAdd;
    gbkRule.section = QStringLiteral("节点");
    gbkRule.key = QStringLiteral("名称");
    gbkRule.value = QStringLiteral("新麒麟节点");

    dep::DeployStep gbkStep;
    gbkStep.id = QStringLiteral("gbk1");
    gbkStep.name = QStringLiteral("修改 GBK 配置");
    gbkStep.type = dep::StepType::ModifyConfig;
    gbkStep.targetPath = gbkPath;
    gbkStep.configEncoding.clear(); // 自动识别并保持原 GB18030 编码
    gbkStep.configRules = {gbkRule};

    const dep::ConfigPreviewResult gbkPrev = dep::previewConfigModification(gbkPath, gbkStep.configRules);
    QVERIFY2(gbkPrev.ok, qPrintable(gbkPrev.error));
    QCOMPARE(gbkPrev.detectedEncoding, QStringLiteral("GB18030"));
    QVERIFY(gbkPrev.afterBytes != gbkPrev.afterText.toUtf8());

    dep::StepExecutionRecord gbkRec = dep::executeStep(gbkStep, 0, QString(), bakDir);
    QCOMPARE(gbkRec.state, dep::StepRunState::Success);

    // 验证磁盘文件仍保持 GB18030 编码且中文未乱码
    {
        QFile gf(gbkPath);
        QVERIFY(gf.open(QIODevice::ReadOnly));
        const QByteArray diskBytes = gf.readAll();
        QString diskEnc;
        const QString diskText = dep::decodeBytesWithEncoding(diskBytes, QString(), &diskEnc);
        QCOMPARE(diskEnc, QStringLiteral("GB18030"));
        QVERIFY(diskText.contains(QStringLiteral("# 中文GBK注释")));
        QVERIFY(diskText.contains(QStringLiteral("名称 = 新麒麟节点")));
    }

    dep::DeployPlan gbkPlan;
    gbkPlan.id = QStringLiteral("gbk-plan");
    gbkPlan.name = QStringLiteral("GBK编码校验");
    gbkPlan.steps = {gbkStep};
    const dep::VerifyResult gbkVerify = dep::verifyFullPlan(gbkPlan);
    QCOMPARE(gbkVerify.passCount, 1);
    QCOMPARE(gbkVerify.mismatchCount, 0);

    // UTF-8 BOM 编码往返验证（CSV Excel 兼容）
    const QByteArray bomBytes = dep::encodeTextWithEncoding(QStringLiteral("格式,备注\nINI,中文\n"), QStringLiteral("UTF-8-BOM"));
    QVERIFY(bomBytes.startsWith("\xEF\xBB\xBF"));
    QString bomDet;
    QCOMPARE(dep::decodeBytesWithEncoding(bomBytes, QString(), &bomDet), QStringLiteral("格式,备注\nINI,中文\n"));
    QCOMPARE(bomDet, QStringLiteral("UTF-8-BOM"));

    // 回退 GBK 配置文件字节级完全还原
    QVERIFY(dep::rollbackStep(&gbkRec));
    QFile gfCheck(gbkPath);
    QVERIFY(gfCheck.open(QIODevice::ReadOnly));
    QCOMPARE(gfCheck.readAll(), gbkOrigBytes);

    // 9. 多层级 XML（5 层嵌套、同名兄弟按属性 [id="primary"] 与序号 [2] 消歧、修改属性/文本/新增节点/插入注释/删除/校验/回退）
    const QString xmlPath = dir.filePath(QStringLiteral("server_deep.xml"));
    const QByteArray origXml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<Platform>\n"
        "  <!-- 保留原有注释 -->\n"
        "  <Cluster>\n"
        "    <Database>\n"
        "      <Connection id=\"primary\" enabled=\"true\">\n"
        "        <Host>10.0.0.1</Host>\n"
        "        <Port>5236</Port>\n"
        "      </Connection>\n"
        "      <Connection id=\"standby\" enabled=\"false\">\n"
        "        <Host>10.0.0.2</Host>\n"
        "        <Port>5236</Port>\n"
        "      </Connection>\n"
        "    </Database>\n"
        "    <Web>\n"
        "      <Connector protocol=\"HTTP/1.1\" port=\"8080\" legacy=\"yes\"/>\n"
        "    </Web>\n"
        "  </Cluster>\n"
        "</Platform>\n";
    {
        QFile xf(xmlPath);
        QVERIFY(xf.open(QIODevice::WriteOnly | QIODevice::Truncate));
        xf.write(origXml);
        xf.close();
    }

    // 9.1 从深层 XML 读取全部节点与属性（验证自动消歧生成 [id="primary"]）
    const QVector<dep::ConfigKeyEntry> xmlKeys = dep::inspectConfigFileKeys(xmlPath);
    QVERIFY(xmlKeys.size() >= 8);
    bool foundPrimaryHost = false;
    bool foundHttpPort = false;
    for (const dep::ConfigKeyEntry &e : xmlKeys) {
        if (e.section == QStringLiteral("xml:Platform/Cluster/Database/Connection[id=\"primary\"]/Host")
            && e.key.isEmpty() && e.currentValue == QStringLiteral("10.0.0.1")) {
            foundPrimaryHost = true;
        }
        if (e.section == QStringLiteral("xml:Platform/Cluster/Web/Connector")
            && e.key == QStringLiteral("@port") && e.currentValue == QStringLiteral("8080")) {
            foundHttpPort = true;
        }
    }
    QVERIFY(foundPrimaryHost);
    QVERIFY(foundHttpPort);

    // 9.2 构造 6 条多层级 XML 规则
    dep::ConfigModifyRule xr1;
    xr1.format = dep::ConfigFileFormat::Xml;
    xr1.action = dep::ConfigModifyAction::SetOrAdd;
    xr1.section = QStringLiteral("Platform/Cluster/Database/Connection[id=\"primary\"]/Host");
    xr1.value = QStringLiteral("${NODE_IP}");

    dep::ConfigModifyRule xr2;
    xr2.format = dep::ConfigFileFormat::Xml;
    xr2.action = dep::ConfigModifyAction::SetOrAdd;
    xr2.section = QStringLiteral("Platform/Cluster/Database/Connection[2]/Port");
    xr2.value = QStringLiteral("5237");

    dep::ConfigModifyRule xr3;
    xr3.format = dep::ConfigFileFormat::Xml;
    xr3.action = dep::ConfigModifyAction::UpdateOnly;
    xr3.section = QStringLiteral("Platform/Cluster/Web/Connector[protocol=\"HTTP/1.1\"]");
    xr3.key = QStringLiteral("@port");
    xr3.value = QStringLiteral("${SVC_PORT}");
    xr3.comment = QStringLiteral("修改HTTP服务端口");

    dep::ConfigModifyRule xr4;
    xr4.format = dep::ConfigFileFormat::Xml;
    xr4.action = dep::ConfigModifyAction::DeleteKey;
    xr4.section = QStringLiteral("Platform/Cluster/Web/Connector[protocol=\"HTTP/1.1\"]");
    xr4.key = QStringLiteral("@legacy");

    dep::ConfigModifyRule xr5;
    xr5.format = dep::ConfigFileFormat::Xml;
    xr5.action = dep::ConfigModifyAction::SetOrAdd;
    xr5.section = QStringLiteral("Platform/Cluster/Monitor/Alert/Enabled");
    xr5.value = QStringLiteral("true");

    dep::ConfigModifyRule xr6;
    xr6.format = dep::ConfigFileFormat::Xml;
    xr6.action = dep::ConfigModifyAction::InsertComment;
    xr6.section = QStringLiteral("Platform/Cluster/Database");
    xr6.value = QStringLiteral("双活数据库节点配置");

    dep::DeployStep xmlStep;
    xmlStep.id = QStringLiteral("xml1");
    xmlStep.name = QStringLiteral("修改多层级 XML 配置");
    xmlStep.type = dep::StepType::ModifyConfig;
    xmlStep.targetPath = xmlPath;
    xmlStep.configRules = {xr1, xr2, xr3, xr4, xr5, xr6};

    dep::DeployPlan xmlPlan;
    xmlPlan.id = QStringLiteral("xml-plan");
    xmlPlan.name = QStringLiteral("深层XML测试");
    xmlPlan.variables = vars;
    xmlPlan.steps = {xmlStep};
    QVERIFY(dep::preflightCheck(xmlPlan).isEmpty());

    const dep::ConfigPreviewResult xPrev = dep::previewConfigModification(xmlPath, xmlStep.configRules, QString(), vars);
    QVERIFY2(xPrev.ok, qPrintable(xPrev.error));
    QCOMPARE(xPrev.appliedRuleCount, 6);
    QVERIFY(xPrev.afterText.contains(QStringLiteral("保留原有注释")));
    QVERIFY(xPrev.afterText.contains(QStringLiteral("修改HTTP服务端口")));
    QVERIFY(xPrev.afterText.contains(QStringLiteral("双活数据库节点配置")));
    QVERIFY(xPrev.afterText.contains(QStringLiteral("10.20.30.40")));
    QVERIFY(xPrev.afterText.contains(QStringLiteral("port=\"8443\"")));
    QVERIFY(!xPrev.afterText.contains(QStringLiteral("legacy=\"yes\"")));
    QVERIFY(xPrev.afterText.contains(QStringLiteral("<Enabled>true</Enabled>")));

    dep::StepExecutionRecord xRec = dep::executeStep(
        xmlStep, 0, QString(), bakDir, {}, {}, QStringLiteral("1"), QString(), QString(), true, vars);
    QCOMPARE(xRec.state, dep::StepRunState::Success);

    const dep::VerifyResult xVerify = dep::verifyFullPlan(xmlPlan);
    QCOMPARE(xVerify.mismatchCount, 0);
    QCOMPARE(xVerify.missingCount, 0);
    QCOMPARE(xVerify.errorCount, 0);
    QCOMPARE(xVerify.passCount, 6);

    // 事务回退字节级还原原始 XML
    QVERIFY(dep::rollbackStep(&xRec));
    QFile xfCheck(xmlPath);
    QVERIFY(xfCheck.open(QIODevice::ReadOnly));
    QCOMPARE(xfCheck.readAll(), origXml);

    // 10. 全方案「配置总表」一键导出/导入总 CSV（含 GB18030 自动识别、合并/替换归组、保留非配置步骤）
    const QString tplCsv = dir.filePath(QStringLiteral("master_tpl.csv"));
    QString csvErr;
    QVERIFY2(dep::exportMasterConfigTemplateCsv(tplCsv, QStringLiteral("UTF-8-BOM"), &csvErr), qPrintable(csvErr));
    QVector<dep::MasterConfigRow> tplRows;
    QVERIFY2(dep::importAllConfigsFromCsv(tplCsv, QString(), &tplRows, &csvErr), qPrintable(csvErr));
    QCOMPARE(tplRows.size(), 5);

    dep::DeployPlan masterPlan;
    masterPlan.id = QStringLiteral("master-cfg-plan");
    masterPlan.name = QStringLiteral("总表归组测试方案");
    dep::DeployStep keepDir;
    keepDir.id = QStringLiteral("keep-mkdir");
    keepDir.name = QStringLiteral("保留的新建目录步骤");
    keepDir.type = dep::StepType::CreateDirectory;
    keepDir.targetPath = dir.filePath(QStringLiteral("kept_dir"));
    dep::DeployStep grp1;
    grp1.id = QStringLiteral("grp-init");
    grp1.name = QStringLiteral("阶段1：目录准备");
    grp1.type = dep::StepType::Group;
    grp1.children = {keepDir};
    masterPlan.steps = {grp1};

    int updatedSteps = 0;
    int createdSteps = 0;
    dep::applyMasterConfigRowsToPlan(&masterPlan, tplRows, /*replaceAllConfigSteps=*/true, &updatedSteps, &createdSteps);
    QCOMPARE(createdSteps, 4); // dm.ini, app.conf(2条合并为1步), /etc/hosts, server.xml
    QCOMPARE(masterPlan.steps.size(), 2); // 阶段1 + 阶段2：配置文件修改
    QCOMPARE(masterPlan.steps.at(0).children.size(), 1);
    QCOMPARE(masterPlan.steps.at(0).children.at(0).type, dep::StepType::CreateDirectory);

    const QVector<dep::MasterConfigRow> extracted = dep::extractAllConfigRows(masterPlan);
    QCOMPARE(extracted.size(), 5);

    // 导出为 GB18030 总 CSV 再以自动编码读回，校验中文与全部字段零损往返
    const QString gbkMasterCsv = dir.filePath(QStringLiteral("master_gbk.csv"));
    QVERIFY2(dep::exportAllConfigsToCsv(extracted, gbkMasterCsv, QStringLiteral("GB18030"), &csvErr), qPrintable(csvErr));
    QVector<dep::MasterConfigRow> gbkRows;
    QVERIFY2(dep::importAllConfigsFromCsv(gbkMasterCsv, QString(), &gbkRows, &csvErr), qPrintable(csvErr));
    QCOMPARE(gbkRows.size(), 5);
    QCOMPARE(gbkRows.at(0).stepName, QStringLiteral("修改达梦参数 dm.ini"));
    // app.conf 两条规则归入同一步骤后，/etc/hosts 位于第 4 行（下标 3），server.xml 位于第 5 行（下标 4）
    QCOMPARE(gbkRows.at(3).runAsUser, QStringLiteral("root"));
    QCOMPARE(gbkRows.at(4).rule.format, dep::ConfigFileFormat::Xml);
    QCOMPARE(gbkRows.at(4).rule.key, QStringLiteral("@port"));

    // 合并模式更新：修改其中一个值并新增一个新文件，原有步骤更新且新增步骤追加
    gbkRows[0].rule.value = QStringLiteral("5237");
    dep::MasterConfigRow extraRow;
    extraRow.groupPath = QStringLiteral("阶段2：配置文件修改");
    extraRow.stepName = QStringLiteral("修改新增配置 extra.conf");
    extraRow.targetPath = QStringLiteral("/opt/app/conf/extra.conf");
    extraRow.rule = dep::ConfigModifyRule{true, dep::ConfigFileFormat::KeyValue, dep::ConfigModifyAction::SetOrAdd,
                                          QString(), QStringLiteral("timeout"), QStringLiteral("30"), QString(), QString()};
    gbkRows.append(extraRow);
    dep::applyMasterConfigRowsToPlan(&masterPlan, gbkRows, /*replaceAllConfigSteps=*/false, &updatedSteps, &createdSteps);
    QCOMPARE(updatedSteps, 4);
    QCOMPARE(createdSteps, 1);
    const QVector<dep::MasterConfigRow> afterMerge = dep::extractAllConfigRows(masterPlan);
    QCOMPARE(afterMerge.size(), 6);
    QCOMPARE(afterMerge.at(0).rule.value, QStringLiteral("5237"));

    // 11. 批量模板生成（按 A 列清单 + 自增序号展开并合并 [NODE__NO_NAME] 节）
    const QString nodesIni = dir.filePath(QStringLiteral("nodes_batch.ini"));
    const QByteArray origNodesIni = QByteArray("[GLOBAL]\nVER=1\n");
    {
        QFile nf(nodesIni);
        QVERIFY(nf.open(QIODevice::WriteOnly));
        nf.write(origNodesIni);
        nf.close();
    }
    dep::ConfigModifyRule batchRule;
    batchRule.enabled = true;
    batchRule.format = dep::ConfigFileFormat::BatchTemplate;
    batchRule.action = dep::ConfigModifyAction::SetOrAdd;
    batchRule.section = QStringLiteral("start=1;mode=ini_merge");
    batchRule.key = QStringLiteral("name_a;name_b;name_c");
    batchRule.value = QStringLiteral(
        "[{ITEM}]\n"
        "TYPE=1\n"
        "NODE_NO={INDEX}\n"
        "ANGE=10\n"
        "SCRIPT=UUU\n"
        "[NODE__NO_NAME]\n"
        "{INDEX}={ITEM}");

    dep::DeployStep batchStep;
    batchStep.id = QStringLiteral("batch-node-step");
    batchStep.name = QStringLiteral("批量生成节点配置");
    batchStep.type = dep::StepType::ModifyConfig;
    batchStep.targetPath = nodesIni;
    batchStep.configRules = {batchRule};

    dep::DeployPlan batchPlan;
    batchPlan.id = QStringLiteral("batch-tpl-plan");
    batchPlan.name = QStringLiteral("批量模板专项测试");
    batchPlan.steps = {batchStep};
    QVERIFY2(dep::preflightCheck(batchPlan).isEmpty(),
             qPrintable(dep::preflightCheck(batchPlan).join(QLatin1Char('\n'))));

    const dep::ConfigPreviewResult bPrev = dep::previewConfigModification(nodesIni, batchStep.configRules);
    QVERIFY2(bPrev.ok, qPrintable(bPrev.error));
    QVERIFY(bPrev.afterText.contains(QStringLiteral("[name_a]\nTYPE=1\nNODE_NO=1\nANGE=10\nSCRIPT=UUU")));
    QVERIFY(bPrev.afterText.contains(QStringLiteral("[name_b]\nTYPE=1\nNODE_NO=2\nANGE=10\nSCRIPT=UUU")));
    QVERIFY(bPrev.afterText.contains(QStringLiteral("[name_c]\nTYPE=1\nNODE_NO=3\nANGE=10\nSCRIPT=UUU")));
    QVERIFY(bPrev.afterText.contains(QStringLiteral("[NODE__NO_NAME]\n1=name_a\n2=name_b\n3=name_c")));
    QCOMPARE(bPrev.afterText.count(QStringLiteral("[NODE__NO_NAME]")), 1); // 同名节合并为 1 处

    dep::StepExecutionRecord bRec = dep::executeStep(batchStep, 0, QString(), dir.filePath(QStringLiteral("batch_bak")));
    QCOMPARE(bRec.state, dep::StepRunState::Success);
    const dep::VerifyResult bVer = dep::verifyFullPlan(batchPlan);
    QCOMPARE(bVer.mismatchCount, 0);
    QCOMPARE(bVer.missingCount, 0);
    QCOMPARE(bVer.errorCount, 0);
    QVERIFY(bVer.passCount >= 1);

    QString bRbErr;
    QVERIFY2(dep::rollbackStep(&bRec, {}, &bRbErr), qPrintable(bRbErr));
    QFile nfCheck(nodesIni);
    QVERIFY(nfCheck.open(QIODevice::ReadOnly));
    QCOMPARE(nfCheck.readAll(), origNodesIni);

    // 11b. [server] 前清空旧配置 + [NODE__NO_NAME] 清空原有序号重排
    const QString srvIni = dir.filePath(QStringLiteral("nodes_server_before.ini"));
    {
        QFile sf(srvIni);
        QVERIFY(sf.open(QIODevice::WriteOnly));
        sf.write("[old_before_1]\nTYPE=9\n\n[old_before_2]\nTYPE=8\n\n[server]\nIP=127.0.0.1\n\n[NODE__NO_NAME]\n1=old_1\n2=old_2\n3=old_3\n4=old_4\n");
        sf.close();
    }
    dep::ConfigModifyRule repRule = batchRule;
    repRule.section = QStringLiteral("start=1;mode=ini_merge;conflict=replace_all;pos=replace_before;anchor=${ANCHOR_SEC}");
    QVector<dep::PlanVariable> batchVars = vars;
    batchVars.append({QStringLiteral("ANCHOR_SEC"), QStringLiteral("server"), QStringLiteral("锚点节名变量")});
    const dep::ConfigPreviewResult repPrev = dep::previewConfigModification(srvIni, {repRule}, QString(), batchVars);
    QVERIFY2(repPrev.ok, qPrintable(repPrev.error));
    QVERIFY(!repPrev.afterText.contains(QStringLiteral("[old_before_1]")));
    QVERIFY(!repPrev.afterText.contains(QStringLiteral("[old_before_2]")));
    QVERIFY(!repPrev.afterText.contains(QStringLiteral("4=old_4")));
    QVERIFY(repPrev.afterText.indexOf(QStringLiteral("[name_a]")) < repPrev.afterText.indexOf(QStringLiteral("[server]")));
    QVERIFY(repPrev.afterText.indexOf(QStringLiteral("[name_c]")) < repPrev.afterText.indexOf(QStringLiteral("[server]")));
    QVERIFY(repPrev.afterText.contains(QStringLiteral("[NODE__NO_NAME]\n1=name_a\n2=name_b\n3=name_c")));

    // 11c. 顺着 [NODE__NO_NAME] 已有最大序号向下排 + [{ITEM}] 放在配置文件最上面
    const QString contIni = dir.filePath(QStringLiteral("nodes_continue_top.ini"));
    {
        QFile cf(contIni);
        QVERIFY(cf.open(QIODevice::WriteOnly));
        cf.write("[server]\nIP=127.0.0.1\n\n[NODE__NO_NAME]\n1=old_1\n2=old_2\n");
        cf.close();
    }
    dep::ConfigModifyRule contRule = batchRule;
    contRule.section = QStringLiteral("start=1;mode=ini_merge;conflict=continue;pos=top");
    contRule.key = QStringLiteral("name_a;name_b");
    const dep::ConfigPreviewResult contPrev = dep::previewConfigModification(contIni, {contRule});
    QVERIFY2(contPrev.ok, qPrintable(contPrev.error));
    QVERIFY(contPrev.afterText.startsWith(QStringLiteral("[name_a]\nTYPE=1\nNODE_NO=3\n")));
    QVERIFY(contPrev.afterText.contains(QStringLiteral("[name_b]\nTYPE=1\nNODE_NO=4\n")));
    QVERIFY(contPrev.afterText.contains(QStringLiteral("[NODE__NO_NAME]\n1=old_1\n2=old_2\n3=name_a\n4=name_b")));

    dep::DeployStep contStep = batchStep;
    contStep.targetPath = contIni;
    contStep.configRules = {contRule};
    dep::DeployPlan contPlan = batchPlan;
    contPlan.steps = {contStep};
    const dep::StepExecutionRecord cRec = dep::executeStep(contStep, 0, QString(), dir.filePath(QStringLiteral("cont_bak")));
    QCOMPARE(cRec.state, dep::StepRunState::Success);
    const dep::VerifyResult cVer = dep::verifyFullPlan(contPlan);
    QCOMPARE(cVer.mismatchCount, 0);
    QCOMPARE(cVer.missingCount, 0);
    QCOMPARE(cVer.errorCount, 0);

    // 11d. 动态节 [{ITEM}] 内直接包含 {INDEX}=15000 时，顺着该节已有最大序号向下排（不覆盖原有 1=/2=）
    const QString dynIdxIni = dir.filePath(QStringLiteral("dyn_idx_continue.ini"));
    {
        QFile df(dynIdxIni);
        QVERIFY(df.open(QIODevice::WriteOnly));
        df.write("[like]\n1=10000\n2=12000\n");
        df.close();
    }
    dep::ConfigModifyRule dynRule;
    dynRule.enabled = true;
    dynRule.format = dep::ConfigFileFormat::BatchTemplate;
    dynRule.action = dep::ConfigModifyAction::SetOrAdd;
    dynRule.section = QStringLiteral("start=1;mode=ini_merge;conflict=continue;pos=top");
    dynRule.key = QStringLiteral("like");
    dynRule.value = QStringLiteral("[{ITEM}]\n{INDEX}=15000");
    const dep::ConfigPreviewResult dynPrev = dep::previewConfigModification(dynIdxIni, {dynRule});
    QVERIFY2(dynPrev.ok, qPrintable(dynPrev.error));
    QVERIFY(dynPrev.afterText.contains(QStringLiteral("1=10000")));
    QVERIFY(dynPrev.afterText.contains(QStringLiteral("2=12000")));
    QVERIFY(dynPrev.afterText.contains(QStringLiteral("3=15000")));

    // raw_block 模式下同样顺着已有最大序号续编
    dynRule.section = QStringLiteral("start=1;mode=raw_block;conflict=continue;pos=top");
    const dep::ConfigPreviewResult dynRawPrev = dep::previewConfigModification(dynIdxIni, {dynRule});
    QVERIFY2(dynRawPrev.ok, qPrintable(dynRawPrev.error));
    QVERIFY(dynRawPrev.afterText.contains(QStringLiteral("3=15000")));
}

void UiTests::deploy_crossFileConsistencyAndSqlExecution()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    // 1. 自然版本号排序（V1.0.2.sql 必须排在 V1.0.10.sql 前面）
    const QStringList sorted = dep::naturalSortStrings(
        {QStringLiteral("V1.0.10_patch.sql"), QStringLiteral("V1.0.2_init.sql"), QStringLiteral("V1.0.100_final.sql")});
    QCOMPARE(sorted, (QStringList{QStringLiteral("V1.0.2_init.sql"), QStringLiteral("V1.0.10_patch.sql"), QStringLiteral("V1.0.100_final.sql")}));

    // 2. 高危 SQL 风险扫描 + 达梦 disql 错误码判定
    const QString riskySql = dir.filePath(QStringLiteral("risky.sql"));
    {
        QFile f(riskySql);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("DROP TABLE t_old;\nTRUNCATE TABLE t_cache;\nDELETE FROM t_users;\n");
        f.close();
    }
    const QStringList risks = dep::scanSqlRiskWarnings(riskySql);
    QVERIFY(risks.size() >= 3);
    QVERIFY(dep::hasDamengDisqlError(QStringLiteral("[-2106]: 第1 行附近出现错误:\n无效的表或视图名")));
    QVERIFY(!dep::hasDamengDisqlError(QStringLiteral("操作已执行\n已用时间: 1.234(毫秒)")));

    // 3. 多配置文件共享变量一致性校验与偏离捕获
    const QString cfg1 = dir.filePath(QStringLiteral("svc1.ini"));
    const QString cfg2 = dir.filePath(QStringLiteral("svc2.conf"));
    {
        QFile f1(cfg1);
        QVERIFY(f1.open(QIODevice::WriteOnly));
        f1.write("[Net]\nhost = old1\n");
        f1.close();
        QFile f2(cfg2);
        QVERIFY(f2.open(QIODevice::WriteOnly));
        f2.write("peer_host = old2\n");
        f2.close();
    }
    dep::DeployPlan plan;
    plan.id = QStringLiteral("cons-sql");
    plan.name = QStringLiteral("跨文件一致与数据库执行测试");
    plan.variables = {
        {QStringLiteral("CLUSTER_HOST"), QStringLiteral("10.99.88.77"), QStringLiteral("集群统一主机")}
    };

    dep::DeployStep c1;
    c1.id = QStringLiteral("c1");
    c1.name = QStringLiteral("改 svc1.ini");
    c1.type = dep::StepType::ModifyConfig;
    c1.targetPath = cfg1;
    c1.configRules = {dep::ConfigModifyRule{true, dep::ConfigFileFormat::Ini, dep::ConfigModifyAction::SetOrAdd,
                                            QStringLiteral("Net"), QStringLiteral("host"), QStringLiteral("${CLUSTER_HOST}"), QString(), QString()}};
    dep::DeployStep c2;
    c2.id = QStringLiteral("c2");
    c2.name = QStringLiteral("改 svc2.conf");
    c2.type = dep::StepType::ModifyConfig;
    c2.targetPath = cfg2;
    c2.configRules = {dep::ConfigModifyRule{true, dep::ConfigFileFormat::KeyValue, dep::ConfigModifyAction::SetOrAdd,
                                            QString(), QStringLiteral("peer_host"), QStringLiteral("${CLUSTER_HOST}"), QString(), QString()}};
    plan.steps = {c1, c2};

    const QMap<QString, QStringList> usage = dep::collectPlanVariableUsage(plan);
    QCOMPARE(usage.value(QStringLiteral("CLUSTER_HOST")).size(), 2);

    const QString bakDir = dir.filePath(QStringLiteral("bak"));
    QCOMPARE(dep::executeStep(c1, 0, QString(), bakDir, {}, {}, QStringLiteral("1"), QString(), QString(), true, plan.variables).state,
             dep::StepRunState::Success);
    QCOMPARE(dep::executeStep(c2, 1, QString(), bakDir, {}, {}, QStringLiteral("2"), QString(), QString(), true, plan.variables).state,
             dep::StepRunState::Success);

    const dep::VerifyResult vOk = dep::verifyFullPlan(plan);
    QCOMPARE(vOk.mismatchCount, 0);
    bool sawConsistencyPass = false;
    for (const dep::VerifyItem &it : vOk.items) {
        if (it.sourceHierarchyNo == QStringLiteral("一致") && it.status == dep::VerifyItemStatus::Pass)
            sawConsistencyPass = true;
    }
    QVERIFY(sawConsistencyPass);

    // 人为改偏 svc2.conf 后，跨文件一致性校验应立刻标红捕获
    {
        QFile f2(cfg2);
        QVERIFY(f2.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f2.write("peer_host = 192.168.0.1\n");
        f2.close();
    }
    const dep::VerifyResult vDrift = dep::verifyFullPlan(plan);
    bool sawConsistencyDrift = false;
    for (const dep::VerifyItem &it : vDrift.items) {
        if (it.sourceHierarchyNo == QStringLiteral("一致") && it.status == dep::VerifyItemStatus::Mismatch)
            sawConsistencyDrift = true;
    }
    QVERIFY(sawConsistencyDrift);

    // 4. Shell 脚本模式（模拟 disql 包装脚本）自动注入 DB_HOST/DB_USER/DB_PWD 及方案变量 + 密码绝不落盘
    const QString shScript = dir.filePath(QStringLiteral("run_disql_wrapper.sh"));
    const QString shOut = dir.filePath(QStringLiteral("sh_env_capture.txt"));
    {
        QFile f(shScript);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QStringLiteral("#!/bin/sh\necho \"$DB_HOST|$DB_PORT|$DB_USER|$DB_PWD|$CLUSTER_HOST\" > %1\n").arg(shOut).toUtf8());
        f.close();
    }
    dep::DbConnectionProfile shProf;
    shProf.id = QStringLiteral("p-sh");
    shProf.name = QStringLiteral("Shell disql 包装环境");
    shProf.engine = dep::DbEngineType::ShellDisql;
    shProf.host = QStringLiteral("10.1.2.3");
    shProf.port = 5236;
    shProf.username = QStringLiteral("SYSDBA");
    shProf.password = QStringLiteral("DmSecret_NeverPersist!");

    dep::DeployStep shStep;
    shStep.id = QStringLiteral("sh1");
    shStep.name = QStringLiteral("执行 disql Shell 脚本");
    shStep.type = dep::StepType::ExecuteSql;
    shStep.dbProfileId = shProf.id;
    shStep.sqlScripts = {dep::SqlScriptItem{true, shScript, QString(), QString()}};

    const dep::StepExecutionRecord shRec = dep::executeStep(
        shStep, 0, QString(), QString(), {}, {}, QStringLiteral("1"), QString(), QString(), true,
        plan.variables, {shProf});
    QCOMPARE(shRec.state, dep::StepRunState::Success);
    QFile cap(shOut);
    QVERIFY(cap.open(QIODevice::ReadOnly));
    QCOMPARE(QString::fromUtf8(cap.readAll()).trimmed(),
             QStringLiteral("10.1.2.3|5236|SYSDBA|DmSecret_NeverPersist!|10.99.88.77"));

    // 数据源密码绝不落盘 JSON
    plan.dbProfiles = {shProf};
    const QString secDir = dir.filePath(QStringLiteral("db_sec"));
    QVERIFY(dep::saveDeployPlans(secDir, {plan}));
    QFile jf(QDir(secDir).filePath(QStringLiteral("deploy/plans.json")));
    QVERIFY(jf.open(QIODevice::ReadOnly));
    const QByteArray jsonBytes = jf.readAll();
    QVERIFY(jsonBytes.contains("\"dbProfiles\""));
    QVERIFY(!jsonBytes.contains("DmSecret_NeverPersist"));

    // 5. SQLite3 真实多 SQL 执行 + 断言校验 + 配对回退脚本
    const QString dbFile = dir.filePath(QStringLiteral("test_exec.db"));
    const QString s1 = dir.filePath(QStringLiteral("01_create.sql"));
    const QString s2 = dir.filePath(QStringLiteral("02_insert.sql"));
    const QString sRb = dir.filePath(QStringLiteral("rb_drop.sql"));
    {
        QFile f1(s1); QVERIFY(f1.open(QIODevice::WriteOnly)); f1.write("CREATE TABLE t_cfg(k TEXT, v TEXT);\n"); f1.close();
        QFile f2(s2); QVERIFY(f2.open(QIODevice::WriteOnly)); f2.write("INSERT INTO t_cfg VALUES('host', '${CLUSTER_HOST}');\n"); f2.close();
        QFile fr(sRb); QVERIFY(fr.open(QIODevice::WriteOnly)); fr.write("DROP TABLE IF EXISTS t_cfg;\n"); fr.close();
    }
    dep::DbConnectionProfile sqProf;
    sqProf.id = QStringLiteral("p-sq");
    sqProf.name = QStringLiteral("SQLite3 测试库");
    sqProf.engine = dep::DbEngineType::Sqlite3;
    sqProf.database = dbFile;

    dep::DeployStep sqlStep;
    sqlStep.id = QStringLiteral("sq1");
    sqlStep.name = QStringLiteral("执行 SQLite 升级");
    sqlStep.type = dep::StepType::ExecuteSql;
    sqlStep.dbProfileId = sqProf.id;
    sqlStep.sqlScripts = {dep::SqlScriptItem{true, s1, QString(), QString()}, dep::SqlScriptItem{true, s2, QString(), QString()}};
    sqlStep.sqlExpandVars = true;
    sqlStep.sqlRollbackScript = sRb;
    sqlStep.sqlVerifyQuery = QStringLiteral("SELECT v FROM t_cfg WHERE k='host';");
    sqlStep.sqlVerifyExpected = QStringLiteral("${CLUSTER_HOST}");

    dep::StepExecutionRecord sqRec = dep::executeStep(
        sqlStep, 0, QString(), QString(), {}, {}, QStringLiteral("1"), QString(), QString(), true,
        plan.variables, {sqProf});
    QCOMPARE(sqRec.state, dep::StepRunState::Success);
    QVERIFY(sqRec.canRollback());

    dep::DeployPlan sqlPlan;
    sqlPlan.id = QStringLiteral("sq-plan");
    sqlPlan.name = QStringLiteral("SQL校验测试");
    sqlPlan.variables = plan.variables;
    sqlPlan.dbProfiles = {sqProf};
    sqlPlan.steps = {sqlStep};
    const dep::VerifyResult sqVerify = dep::verifyFullPlan(sqlPlan);
    QCOMPARE(sqVerify.passCount, 1);
    QCOMPARE(sqVerify.mismatchCount, 0);

    // 回退后表被删除，校验查询应报错
    QVERIFY(dep::rollbackStep(&sqRec));
    QCOMPARE(sqRec.state, dep::StepRunState::RolledBack);
    const dep::VerifyResult sqAfterRb = dep::verifyFullPlan(sqlPlan);
    QCOMPARE(sqAfterRb.errorCount, 1);
}

void UiTests::deploy_uiWorkflowAndScreenshots()
{
    QTemporaryDir dir;
    ToolRegistry registry;
    auto tool = std::make_unique<DeployTool>();
    DeployTool *depTool = tool.get();
    QVERIFY(registry.add(std::move(tool)));

    auto platform = std::make_unique<PlatformServices>(DataPaths(dir.path() + QStringLiteral("/data")));
    MainWindow window(std::move(platform), std::move(registry));
    window.resize(1180, 740);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    QVERIFY(depTool->configPage() && depTool->executePage() && depTool->verifyPage());
    QVERIFY(depTool->configPage()->loadSamplePlan());
    shot(&window, QStringLiteral("deploy-config"));

    QVERIFY(window.selectPageById(QStringLiteral("execute")));
    depTool->executePage()->executeFullSyncForTest();
    QCOMPARE(depTool->executePage()->records().size(), 7);
    for (const dep::StepExecutionRecord &r : depTool->executePage()->records())
        QCOMPARE(r.state, dep::StepRunState::Success);
    shot(&window, QStringLiteral("deploy-execute"));

    QVERIFY(window.selectPageById(QStringLiteral("verify")));
    depTool->verifyPage()->verifyFullSyncForTest();
    QCOMPARE(depTool->verifyPage()->result().mismatchCount, 0);
    QCOMPARE(depTool->verifyPage()->result().overriddenCount, 3);
    shot(&window, QStringLiteral("deploy-verify"));
}

void UiTests::phase1_svgIconsPinyinSearchAndToastComponents()
{
    ToolRegistry reg;
    QString err;
    QVERIFY2(registerBuiltinTools(reg, &err), qPrintable(err));
    QCOMPARE(reg.count(), 10);

    QSet<QString> iconKeys;
    QVector<ToolInfo> infos;
    QVector<bool> avail;
    const Theme &theme = Theme::workbench();

    for (int i = 0; i < reg.count(); ++i) {
        const ToolInfo info = reg.at(i)->info();
        QVERIFY(!info.category.trimmed().isEmpty());
        QVERIFY(!info.keywords.isEmpty());
        QVERIFY2(!iconKeys.contains(info.iconKey),
                 qPrintable(QStringLiteral("Duplicate iconKey: %1").arg(info.iconKey)));
        iconKeys.insert(info.iconKey);

        const QPixmap px = IconFactory::pixmap(info.iconKey, 30, theme.primary, 2.0, theme.accent);
        QVERIFY(!px.isNull());
        QVERIFY(px.width() > 0 && px.height() > 0);
        infos.append(info);
        avail.append(true);
    }

    // 确认三个新增工具的 SVG 图标像素互不相同（彻底解决撞车）
    const QImage imgCore = IconFactory::pixmap(QStringLiteral("core-analyze"), 32, theme.primary, 1.0, theme.accent).toImage();
    const QImage imgFilter = IconFactory::pixmap(QStringLiteral("filter-unique"), 32, theme.primary, 1.0, theme.accent).toImage();
    const QImage imgParam = IconFactory::pixmap(QStringLiteral("param-check"), 32, theme.primary, 1.0, theme.accent).toImage();
    QVERIFY(imgCore != imgFilter);
    QVERIFY(imgCore != imgParam);
    QVERIFY(imgFilter != imgParam);

    // 验证 Ctrl+K 拼音首字母与英文别名检索
    QuickLauncherDialog launcher;
    launcher.setTools(infos, avail);
    launcher.setQuery(QStringLiteral("wjdb"));
    QCOMPARE(launcher.matchedCount(), 1);
    launcher.setQuery(QStringLiteral("ptbs"));
    QCOMPARE(launcher.matchedCount(), 1);
    launcher.setQuery(QStringLiteral("bfx"));
    QCOMPARE(launcher.matchedCount(), 1);
    launcher.setQuery(QStringLiteral("sxqz"));
    QCOMPARE(launcher.matchedCount(), 1);
    launcher.setQuery(QStringLiteral("csjc"));
    QCOMPARE(launcher.matchedCount(), 1);

    // 验证 Toast / InfoBar / EmptyState 共用组件
    QWidget host;
    host.resize(800, 500);
    host.show();
    QFrame *toast = ui::showToast(&host, ui::ToastTone::Success, QStringLiteral("保存成功"), 500);
    QVERIFY(toast != nullptr);
    QVERIFY(toast->isVisible());
    toast->close();

    QScopedPointer<QFrame> bar(ui::makeInfoBar(ui::ToastTone::Warning, QStringLiteral("注意：请先备份")));
    QVERIFY(bar != nullptr);

    bool actionFired = false;
    QScopedPointer<QFrame> empty(ui::makeEmptyState(
        QStringLiteral("compare"), QStringLiteral("尚未加载文件"),
        QStringLiteral("拖入文件或点击下方按钮开始"),
        QStringLiteral("选择文件"), [&]() { actionFired = true; }));
    QVERIFY(empty != nullptr);
    auto *cta = empty->findChild<QPushButton *>();
    QVERIFY(cta != nullptr);
    cta->click();
    QVERIFY(actionFired);
}

void UiTests::phase2_collapsibleSidebarPinnedRecentAndOpenTabs()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const DataPaths paths(dir.path() + QStringLiteral("/data"));

    {
        ToolRegistry reg;
        QVERIFY(registerBuiltinTools(reg));
        auto platform = std::make_unique<PlatformServices>(paths);
        MainWindow w(std::move(platform), std::move(reg));
        w.resize(1180, 740);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        w.activateWindow();
        QApplication::processEvents();

        // 初始展开态 + 打开 1 个工具标签
        QVERIFY(!w.isSidebarCollapsed());
        QCOMPARE(w.toolRail()->width(), ToolRail::kExpandedWidth);
        QCOMPARE(w.openToolTabCount(), 1);

        // 切换多个工具：顶部多标签累计 + 最近使用记录更新
        QVERIFY(w.selectToolById(QStringLiteral("compare")));
        QVERIFY(w.selectToolById(QStringLiteral("deploy")));
        QCOMPARE(w.openToolTabCount(), 3);
        QVERIFY(w.recentToolIds().contains(QStringLiteral("deploy")));
        QCOMPARE(w.recentToolIds().first(), QStringLiteral("deploy"));

        // 关闭中间标签（compare）
        w.closeToolTab(1);
        QCOMPARE(w.openToolTabCount(), 2);

        // 点击侧栏折叠按钮切换到 52px 图标栏
        auto *toggleBtn = w.findChild<QToolButton *>(QStringLiteral("sidebarToggleBtn"));
        QVERIFY(toggleBtn != nullptr);
        toggleBtn->click();
        QVERIFY(w.isSidebarCollapsed());
        QCOMPARE(w.toolRail()->width(), ToolRail::kCollapsedWidth);

        // 切换常用置顶并过滤
        w.toolRail()->togglePin(QStringLiteral("task-demo"));
        QVERIFY(w.toolRail()->isToolPinned(QStringLiteral("task-demo")));
        w.toolRail()->setFilterMode(ToolRail::FilterMode::Pinned);
        QVERIFY(!w.toolRail()->isRowHidden(w.currentToolIndex()));

        QVERIFY(w.saveSessionState());
    }

    // 重启后验证侧栏折叠态、常用置顶与最近使用持久化恢复
    {
        ToolRegistry reg;
        QVERIFY(registerBuiltinTools(reg));
        auto platform = std::make_unique<PlatformServices>(paths);
        MainWindow w2(std::move(platform), std::move(reg));
        QVERIFY(w2.loadSessionState(false, true));
        QVERIFY(w2.isSidebarCollapsed());
        QVERIFY(w2.toolRail()->isToolPinned(QStringLiteral("task-demo")));
        QVERIFY(w2.recentToolIds().contains(QStringLiteral("deploy")));
    }
}

void UiTests::phase3_darkThemeDensityAndCommandPalette()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const DataPaths paths(dir.path() + QStringLiteral("/data"));

    // 验证浅色 / 深色与标准 / 紧凑 QSS 均 100% 展开无残留 @token@
    const QString darkCompactQss = Theme::dark(UiDensity::Compact).styleSheet();
    QVERIFY(!darkCompactQss.isEmpty());
    QVERIFY(!darkCompactQss.contains(QLatin1Char('@')));
    QVERIFY(darkCompactQss.contains(QStringLiteral("#0b0f19")));
    QVERIFY(darkCompactQss.contains(QStringLiteral("height: 21px")));

    // 验证全局命令面板同时支持工具与命令检索
    QuickLauncherDialog dlg;
    QVector<QuickLauncherDialog::CommandItem> cmds;
    cmds.append({QStringLiteral("toggle-theme"), QStringLiteral("切换至深色护眼主题"),
                 QStringLiteral("切换主题"), QStringLiteral("overview"),
                 QStringList{QStringLiteral("dark"), QStringLiteral("深色")},
                 QStringLiteral("Ctrl+Shift+T")});
    dlg.setTools({}, {});
    dlg.setCommands(cmds);
    dlg.setQuery(QStringLiteral("dark"));
    QCOMPARE(dlg.matchedCount(), 1);

    // 验证 MainWindow 实时换肤/紧凑密度命令及重启持久化
    {
        ToolRegistry reg;
        QVERIFY(registerBuiltinTools(reg));
        auto platform = std::make_unique<PlatformServices>(paths);
        MainWindow w(std::move(platform), std::move(reg));
        QCOMPARE(w.themeMode(), ThemeMode::Dark);
        QCOMPARE(w.uiDensity(), UiDensity::Standard);

        QVERIFY(w.executeGlobalCommand(QStringLiteral("toggle-theme")));
        QVERIFY(w.executeGlobalCommand(QStringLiteral("toggle-density")));
        QCOMPARE(w.themeMode(), ThemeMode::Light);
        QCOMPARE(w.uiDensity(), UiDensity::Compact);
        QCOMPARE(Theme::activeMode(), ThemeMode::Light);
        QCOMPARE(Theme::activeDensity(), UiDensity::Compact);
        QVERIFY(w.saveSessionState());
    }

    Theme::setActive(ThemeMode::Dark, UiDensity::Standard);
    {
        ToolRegistry reg;
        QVERIFY(registerBuiltinTools(reg));
        auto platform = std::make_unique<PlatformServices>(paths);
        MainWindow w2(std::move(platform), std::move(reg));
        QVERIFY(w2.loadSessionState(false, false));
        QCOMPARE(w2.themeMode(), ThemeMode::Light);
        QCOMPARE(w2.uiDensity(), UiDensity::Compact);
    }

    // 恢复默认深空黑曜石标准主题
    Theme::setActive(ThemeMode::Dark, UiDensity::Standard);
}

void UiTests::threeMergedTools_sampleAndRevertAlignment()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const DataPaths paths(dir.path() + QStringLiteral("/data"));

    ToolRegistry reg;
    QVERIFY(registerBuiltinTools(reg));
    auto platform = std::make_unique<PlatformServices>(paths);
    MainWindow w(std::move(platform), std::move(reg));
    w.resize(1180, 740);
    w.show();
    QVERIFY(QTest::qWaitForWindowExposed(&w));

    // 1. 崩溃分析：示例 + 示例回退
    QVERIFY(w.selectToolById(QStringLiteral("core-analyze-high")));
    QWidget *corePage = w.currentView()->pageWidget(0);
    auto *coreSampleBtn = corePage->findChild<QPushButton *>(QStringLiteral("sampleButton"));
    auto *coreRevertBtn = corePage->findChild<QPushButton *>(QStringLiteral("revertSampleButton"));
    auto *coreEdit = corePage->findChild<QLineEdit *>(QStringLiteral("coreFileEdit"));
    QVERIFY(coreSampleBtn && coreRevertBtn && coreEdit);
    QVERIFY(!coreRevertBtn->isEnabled());
    coreSampleBtn->click();
    QVERIFY(coreRevertBtn->isEnabled());
    QVERIFY(coreEdit->text().contains(QStringLiteral("sample_scada_svr")));
    shot(&w, QStringLiteral("core-analyze-sample-light"));
    coreRevertBtn->click();
    QVERIFY(!coreRevertBtn->isEnabled());
    QVERIFY(!coreEdit->text().contains(QStringLiteral("sample_scada_svr")));

    // 2. 筛选去重：示例 + 示例回退
    QVERIFY(w.selectToolById(QStringLiteral("filter-unique-high")));
    QWidget *filterPage = w.currentView()->pageWidget(0);
    auto *filterSampleBtn = filterPage->findChild<QPushButton *>(QStringLiteral("highFilter.sample"));
    auto *filterRevertBtn = filterPage->findChild<QPushButton *>(QStringLiteral("highFilter.revertSample"));
    auto *filterMatched = filterPage->findChild<QLabel *>(QStringLiteral("highFilter.matchedCount"));
    QVERIFY(filterSampleBtn && filterRevertBtn && filterMatched);
    QVERIFY(!filterRevertBtn->isEnabled());
    filterSampleBtn->click();
    QVERIFY(filterRevertBtn->isEnabled());
    QVERIFY(filterMatched->text().toInt() > 0);
    shot(&w, QStringLiteral("filter-unique-sample-light"));
    filterRevertBtn->click();
    QVERIFY(!filterRevertBtn->isEnabled());
    QCOMPARE(filterMatched->text(), QStringLiteral("0"));

    // 3. 参数检查：示例 + 示例回退（同时验证深色主题下数据态截图）
    QVERIFY(w.selectToolById(QStringLiteral("param-check-high")));
    QWidget *paramPage = w.currentView()->pageWidget(0);
    auto *paramSampleBtn = paramPage->findChild<QPushButton *>(QStringLiteral("paramCheck.sample"));
    auto *paramRevertBtn = paramPage->findChild<QPushButton *>(QStringLiteral("paramCheck.revertSample"));
    QVERIFY(paramSampleBtn && paramRevertBtn);
    QVERIFY(!paramRevertBtn->isEnabled());
    paramSampleBtn->click();
    QVERIFY(paramRevertBtn->isEnabled());
    shot(&w, QStringLiteral("param-check-sample-light"));

    w.setAppearance(ThemeMode::Dark, UiDensity::Standard);
    shot(&w, QStringLiteral("param-check-sample-dark"));

    // 4. 本机信息实时硬件环形仪表盘（深色 + 浅色）
    QVERIFY(w.selectToolById(QStringLiteral("sysinfo")));
    shot(&w, QStringLiteral("sysinfo-gauges-dark"));
    w.setAppearance(ThemeMode::Light, UiDensity::Standard);
    shot(&w, QStringLiteral("sysinfo-gauges-light"));

    QVERIFY(w.selectToolById(QStringLiteral("param-check-high")));
    paramRevertBtn->click();
    QVERIFY(!paramRevertBtn->isEnabled());
}

void UiTests::deploy_batchTemplateReplaceSameKeysInPlace()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString cfgPath = dir.filePath(QStringLiteral("kv_tab.conf"));
    {
        QFile f(cfgPath);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write("id\t111\nname\ttom\nname\tjam\nname\ttim\nport\t8080\n");
    }

    // 1. 原位将 3 个旧 name 值替换为 3 个新值，id 与 port 位置不变
    dep::ConfigModifyRule rule;
    rule.format = dep::ConfigFileFormat::BatchTemplate;
    rule.action = dep::ConfigModifyAction::SetOrAdd;
    rule.section = QStringLiteral("start=1;mode=replace_keys;conflict=overwrite;pos=bottom");
    rule.key = QStringLiteral("alice;bob;charlie");
    rule.value = QStringLiteral("name\t{ITEM}");

    const dep::ConfigPreviewResult prev = dep::previewConfigModification(cfgPath, {rule}, {}, {});
    QVERIFY2(prev.ok, qPrintable(prev.error));
    QCOMPARE(prev.afterText, QStringLiteral("id\t111\nname\talice\nname\tbob\nname\tcharlie\nport\t8080\n"));

    // 2. 新列表仅 2 项时也应清空全部 3 个旧 name 行，不留残余
    rule.key = QStringLiteral("neo;trinity");
    const dep::ConfigPreviewResult prev2 = dep::previewConfigModification(cfgPath, {rule}, {}, {});
    QVERIFY2(prev2.ok, qPrintable(prev2.error));
    QCOMPARE(prev2.afterText, QStringLiteral("id\t111\nname\tneo\nname\ttrinity\nport\t8080\n"));

    // 3. 多 [Section] 文件按节限定替换：指定 section=workers（或模板首行带 [workers]）时绝不误伤 [global] 同名键
    const QString iniPath = dir.filePath(QStringLiteral("scoped.ini"));
    {
        QFile f(iniPath);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write("[global]\nname = master\nport = 9000\n\n[workers]\nname = old1\nname = old2\nrole = compute\n");
    }
    dep::ConfigModifyRule secRule;
    secRule.format = dep::ConfigFileFormat::BatchTemplate;
    secRule.action = dep::ConfigModifyAction::SetOrAdd;
    secRule.section = QStringLiteral("mode=replace_keys;section=workers");
    secRule.key = QStringLiteral("w1;w2;w3");
    secRule.value = QStringLiteral("name = {ITEM}");
    const dep::ConfigPreviewResult prev3 = dep::previewConfigModification(iniPath, {secRule}, {}, {});
    QVERIFY2(prev3.ok, qPrintable(prev3.error));
    QVERIFY(prev3.afterText.contains(QStringLiteral("[global]\nname = master\nport = 9000")));
    QVERIFY(!prev3.afterText.contains(QStringLiteral("old1")));
    QVERIFY(!prev3.afterText.contains(QStringLiteral("old2")));
    QVERIFY(prev3.afterText.contains(QStringLiteral("[workers]\nname = w1\nname = w2\nname = w3\nrole = compute")));
}

void UiTests::wave2_splitViewAndIntentBus()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    auto platform = std::make_unique<PlatformServices>(DataPaths(dir.filePath(QStringLiteral("d"))));
    ToolRegistry registry;
    registerBuiltinTools(registry);
    MainWindow w(std::move(platform), std::move(registry), nullptr, QStringLiteral("core-analyze-high"));
    w.resize(1360, 820);
    w.show();

    // 1. 加载崩溃分析示例并点击“分屏对比” → 通过 Intent 总线在右侧分屏打开“文件对比”并载入报告
    QWidget *corePage = w.currentView()->pageWidget(0);
    auto *sampleBtn = corePage->findChild<QPushButton *>(QStringLiteral("sampleButton"));
    auto *compareSplitBtn = corePage->findChild<QPushButton *>(QStringLiteral("compareSplitButton"));
    QVERIFY(sampleBtn && compareSplitBtn);
    sampleBtn->click();
    QVERIFY(compareSplitBtn->isEnabled());
    compareSplitBtn->click();

    QVERIFY(w.isSplitViewActive());
    QCOMPARE(w.currentToolId(), QStringLiteral("core-analyze-high"));
    QCOMPARE(w.splitToolId(), QStringLiteral("compare"));
    // 回归校验：加载崩溃分析示例后，步骤详情框必须立刻刷新，不能停留在“尚未执行”
    auto *stepDetail = corePage->findChild<QPlainTextEdit *>(QStringLiteral("stepDetailView"));
    QVERIFY(stepDetail);
    QVERIFY(!stepDetail->toPlainText().contains(QStringLiteral("尚未执行")));
    shot(&w, QStringLiteral("wave2-split-light"));

    w.setAppearance(ThemeMode::Dark, UiDensity::Standard);
    shot(&w, QStringLiteral("wave2-split-dark"));

    // 2. 交换左右分屏工具
    w.swapSplitPanes();
    QVERIFY(w.isSplitViewActive());
    QCOMPARE(w.currentToolId(), QStringLiteral("compare"));
    QCOMPARE(w.splitToolId(), QStringLiteral("core-analyze-high"));

    // 3. 通过全局命令关闭分屏
    QVERIFY(w.executeGlobalCommand(QStringLiteral("toggle-split")));
    QVERIFY(!w.isSplitViewActive());
    QCOMPARE(w.currentToolId(), QStringLiteral("compare"));
    w.setAppearance(ThemeMode::Light, UiDensity::Standard);
}

void UiTests::deploy_tarSymlinkEscapeRejectedAndRelativeAllowed()
{
#ifdef Q_OS_UNIX
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    // 1. 合法包内相对符号链接（如动态库 liba.so -> liba.so.1）应放行
    const QString okDir = dir.filePath(QStringLiteral("ok_pkg"));
    QVERIFY(QDir().mkpath(okDir + QStringLiteral("/lib")));
    {
        QFile f(okDir + QStringLiteral("/lib/liba.so.1"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("elf");
    }
    QVERIFY(QFile::link(QStringLiteral("liba.so.1"), okDir + QStringLiteral("/lib/liba.so")));
    const QString okTar = dir.filePath(QStringLiteral("ok.tar"));
    QCOMPARE(QProcess::execute(QStringLiteral("tar"), {QStringLiteral("-cf"), okTar, QStringLiteral("-C"), okDir, QStringLiteral(".")}), 0);

    QStringList okEntries;
    QString err;
    QVERIFY2(dep::listArchiveEntries(okTar, &okEntries, &err), qPrintable(err));

    // 2. 逃逸包外的恶意符号链接（../../etc/passwd）必须拦截
    const QString badDir = dir.filePath(QStringLiteral("bad_pkg"));
    QVERIFY(QDir().mkpath(badDir));
    QVERIFY(QFile::link(QStringLiteral("../../etc/passwd"), badDir + QStringLiteral("/escape_link")));
    const QString badTar = dir.filePath(QStringLiteral("bad.tar"));
    QCOMPARE(QProcess::execute(QStringLiteral("tar"), {QStringLiteral("-cf"), badTar, QStringLiteral("-C"), badDir, QStringLiteral(".")}), 0);

    QStringList badEntries;
    err.clear();
    QVERIFY(!dep::listArchiveEntries(badTar, &badEntries, &err));
    QVERIFY(err.contains(QStringLiteral("符号链接")));
#endif
}

void UiTests::customScripts_addPersistExecuteAndSample()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString dataRoot = dir.filePath(QStringLiteral("data"));

    // 1. 新增自定义脚本并执行（含参数、标准输出与标准错误）
    QString addedId;
    {
        auto platform = std::make_unique<PlatformServices>(DataPaths(dataRoot));
        ToolRegistry registry;
        QVERIFY(registerBuiltinTools(registry));
        MainWindow w(std::move(platform), std::move(registry), nullptr, QStringLiteral("custom-scripts"));
        w.resize(1280, 780);
        w.show();

        auto *page = qobject_cast<CustomScriptsPage *>(w.currentView()->pageWidget(0));
        QVERIFY(page);
        QCOMPARE(page->scriptCount(), 0);

        CustomScriptItem item;
        item.name = QStringLiteral("回显与参数测试");
        item.category = QStringLiteral("巡检");
        item.interpreter = QStringLiteral("sh");
        item.defaultArgs = QStringLiteral("hello_tw \"arg two\"");
        item.scriptContent = QStringLiteral(
            "echo \"OUT:$1|$2\"\n"
            "echo \"WARN_LINE\" >&2\n");
        addedId = page->addScript(item, true);
        QCOMPARE(page->scriptCount(), 1);

        QSignalSpy finished(page, &CustomScriptsPage::scriptFinished);
        QVERIFY(page->runCurrentScript());
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
        QVERIFY2(finished.first().at(1).toBool(), qPrintable(page->currentOutputText()));
        QCOMPARE(finished.first().at(2).toInt(), 0);
        QCOMPARE(page->lastRunStatus(), QStringLiteral("成功"));
        QVERIFY(page->currentOutputText().contains(QStringLiteral("OUT:hello_tw|arg two")));
        QVERIFY(page->currentOutputText().contains(QStringLiteral("WARN_LINE")));
        QCOMPARE(page->historyCount(), 1);

        // 2. 执行返回非 0 退出码的脚本，验证失败状态与退出码捕获
        CustomScriptItem failItem;
        failItem.name = QStringLiteral("失败退出码验证");
        failItem.interpreter = QStringLiteral("sh");
        failItem.scriptContent = QStringLiteral("echo 'about to fail' >&2\nexit 7\n");
        page->addScript(failItem, true);
        QVERIFY(page->runCurrentScript());
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 2, 5000);
        QCOMPARE(finished.at(1).at(1).toBool(), false);
        QCOMPARE(finished.at(1).at(2).toInt(), 7);
        QCOMPARE(page->lastRunStatus(), QStringLiteral("失败"));
        QCOMPARE(page->lastExitCode(), 7);
        QCOMPARE(page->historyCount(), 2);

        // 3. 示例加载 + 浅色/深色实机截屏 + 示例回退
        page->loadSample();
        QVERIFY(page->isSampleActive());
        QVERIFY(page->scriptCount() >= 5);
        shot(&w, QStringLiteral("custom-scripts-light"));
        w.setAppearance(ThemeMode::Dark, UiDensity::Standard);
        shot(&w, QStringLiteral("custom-scripts-dark"));
        w.setAppearance(ThemeMode::Light, UiDensity::Standard);

        page->revertSample();
        QVERIFY(!page->isSampleActive());
        QCOMPARE(page->scriptCount(), 2);
    }

    // 4. 重建窗口验证 scripts.json 持久化
    {
        auto platform = std::make_unique<PlatformServices>(DataPaths(dataRoot));
        ToolRegistry registry;
        QVERIFY(registerBuiltinTools(registry));
        MainWindow w(std::move(platform), std::move(registry), nullptr, QStringLiteral("custom-scripts"));
        auto *page = qobject_cast<CustomScriptsPage *>(w.currentView()->pageWidget(0));
        QVERIFY(page);
        QCOMPARE(page->scriptCount(), 2);
        QVERIFY(page->selectScriptById(addedId));
    }
}

void UiTests::aiNextGen_missionControlCopilotMarkdownAndScriptInjection()
{
    // 1. 验证外部开源组件 MD4C (CommonMark + GFM) 表格与代码块 HTML 渲染
    const QString md = QStringLiteral(
        "### 巡检报告\n"
        "| 指标 | 值 |\n"
        "| --- | --- |\n"
        "| CPU | `18%` |\n\n"
        "```bash\n"
        "echo ok\n"
        "```\n");
    const QString html = MarkdownRenderer::toBodyHtml(md);
    QVERIFY(html.contains(QStringLiteral("<table>")));
    QVERIFY(html.contains(QStringLiteral("<code>18%</code>")));
    QVERIFY(html.contains(QStringLiteral("<pre><code")));

    // 2. 启动 AI 次世代态势工作台并截屏（深空黑曜石 + 极昼科技双主题）
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    auto platform = std::make_unique<PlatformServices>(DataPaths(dir.filePath(QStringLiteral("data"))));
    ToolRegistry registry;
    QVERIFY(registerBuiltinTools(registry));
    MainWindow w(std::move(platform), std::move(registry), nullptr, QStringLiteral("welcome"));
    w.setAppearance(ThemeMode::Dark, UiDensity::Standard);
    w.resize(1380, 840);
    w.show();
    QTest::qWait(60);
    shot(&w, QStringLiteral("ai-nextgen-home-dark"));

    w.setAppearance(ThemeMode::Light, UiDensity::Standard);
    QTest::qWait(30);
    shot(&w, QStringLiteral("ai-nextgen-home-light"));
    w.setAppearance(ThemeMode::Dark, UiDensity::Standard);

    // 3. 从首页极光 AI 指令栏直接发起自然语言脚本生成请求
    QWidget *homePage = w.currentView()->pageWidget(0);
    auto *promptEdit = homePage->findChild<QLineEdit *>(QStringLiteral("welcome.aiPromptEdit"));
    auto *askBtn = homePage->findChild<QPushButton *>(QStringLiteral("welcome.aiAskBtn"));
    QVERIFY(promptEdit && askBtn);
    QVERIFY(!w.isAiCopilotVisible());

    QSignalSpy aiDone(w.aiCopilotPanel(), &AiCopilotPanel::responseCompleted);
    promptEdit->setText(QStringLiteral("请生成一段 Python3 日志错误聚合分析脚本"));
    askBtn->click();
    QVERIFY(w.isAiCopilotVisible());
    QTRY_COMPARE_WITH_TIMEOUT(aiDone.count(), 1, 5000);
    QCOMPARE(w.aiCopilotPanel()->latestExtractedCode().interpreter, QStringLiteral("python3"));
    QVERIFY(!w.aiCopilotPanel()->latestExtractedCode().code.isEmpty());
    shot(&w, QStringLiteral("ai-nextgen-copilot-dark"));

    // 4. 一键将 AI 生成的 Python 脚本注入「自定义脚本」模块并开启 QSourceHighliter 语法高亮
    QVERIFY(w.aiCopilotPanel()->injectLatestCodeToCustomScripts());
    QCOMPARE(w.currentToolId(), QStringLiteral("custom-scripts"));
    auto *csPage = qobject_cast<CustomScriptsPage *>(w.currentView()->pageWidget(0));
    QVERIFY(csPage);
    QCOMPARE(csPage->scriptCount(), 1);
    shot(&w, QStringLiteral("ai-nextgen-script-highlight-dark"));
}

void UiTests::aiNextGen_hardeningThemeProcessGroupTimeoutAndLayout()
{
    // 1. MD4C MD_FLAG_NOHTML 安全转义验证：阻断原始 HTML 标签透传
    const QString unsafeMd = QStringLiteral("报警日志：<script>alert(1)</script> 与 <img src=\"http://evil.local/x.png\"> 及泛型 `std::vector<int>`");
    const QString safeHtml = MarkdownRenderer::toBodyHtml(unsafeMd);
    QVERIFY(!safeHtml.contains(QStringLiteral("<script>"), Qt::CaseInsensitive));
    QVERIFY(!safeHtml.contains(QStringLiteral("<img"), Qt::CaseInsensitive));

    // 2. 多代码块智能提取：前有 JSON 数据示例、后有 Bash 脚本时应精准选中可执行 Bash 块
    const QString multiMd = QStringLiteral(
        "配置样例：\n```json\n{\"port\": 8080}\n```\n\n修复执行脚本：\n```bash\n#!/usr/bin/env bash\necho fix_applied\n```\n");
    const AiCopilotPanel::ExtractedCode ex = AiCopilotPanel::extractCodeBlock(multiMd, QStringLiteral("修复端口配置"));
    QCOMPARE(ex.interpreter, QStringLiteral("bash"));
    QVERIFY(ex.code.contains(QStringLiteral("echo fix_applied")));
    QVERIFY(!ex.code.contains(QStringLiteral("\"port\"")));

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const DataPaths paths(dir.filePath(QStringLiteral("data")));

    // 3. AI 副驾配置 0600 持久化（绝不落盘 API Key）、手动中断与不可达超时无感降级
    {
        auto platform = std::make_unique<PlatformServices>(paths);
        ToolRegistry registry;
        QVERIFY(registerBuiltinTools(registry));
        MainWindow w(std::move(platform), std::move(registry), nullptr, QStringLiteral("welcome"));
        w.resize(1100, 720);
        w.show();

        // 3a. 切换暗黑 <-> 极昼主题时，LogPanel 既有日志前景色必须实时同步刷新（消除白底白字）
        w.setAppearance(ThemeMode::Dark, UiDensity::Standard);
        QTextCursor darkCur(w.logPanel()->view()->document());
        darkCur.movePosition(QTextCursor::Start);
        darkCur.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor, 1);
        const QColor darkLogFg = darkCur.charFormat().foreground().color();

        w.setAppearance(ThemeMode::Light, UiDensity::Standard);
        QTextCursor lightCur(w.logPanel()->view()->document());
        lightCur.movePosition(QTextCursor::Start);
        lightCur.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor, 1);
        const QColor lightLogFg = lightCur.charFormat().foreground().color();
        QVERIFY(darkLogFg != lightLogFg);
        QCOMPARE(lightLogFg, Theme::workbench().logColor(LogLevel::Info));

        // 3b. 窄窗口下「分屏 + AI 副驾」同时开启时自动折叠左侧栏保障工作区宽度，且 F6 焦点环可达
        w.setSidebarCollapsed(false);
        QVERIFY(!w.isSidebarCollapsed());
        QVERIFY(w.openSplitToolById(QStringLiteral("compare")));
        w.setAiCopilotVisible(true);
        QVERIFY(w.isSidebarCollapsed());
        for (int z = 0; z < 7; ++z)
            w.cycleFocus();

        // 3c. 引擎配置 0600 落盘且 API Key 零泄漏
        AiCopilotPanel *ai = w.aiCopilotPanel();
        ai->setEngineConfig(AiCopilotPanel::EngineMode::OnlineOpenAiCompatible,
                            QStringLiteral("http://127.0.0.1:1/v1/chat/completions"),
                            QStringLiteral("qwen2.5-coder:14b"),
                            QStringLiteral("sk-SUPER-SECRET-NEVER-PERSIST-999"),
                            true);
        const QString iniFile = dir.filePath(QStringLiteral("data/config/ai_copilot.ini"));
        QVERIFY(QFile::exists(iniFile));
#ifdef Q_OS_UNIX
        const QFileDevice::Permissions perms = QFileInfo(iniFile).permissions();
        QVERIFY(!(perms & QFileDevice::ReadGroup));
        QVERIFY(!(perms & QFileDevice::ReadOther));
#endif
        QFile rawIni(iniFile);
        QVERIFY(rawIni.open(QIODevice::ReadOnly));
        const QByteArray rawBytes = rawIni.readAll();
        QVERIFY(rawBytes.contains("qwen2.5-coder:14b"));
        QVERIFY(!rawBytes.contains("sk-SUPER-SECRET-NEVER-PERSIST-999"));

        // 3d. 在线不可达 / 超时自动无感降级到内置离线专家引擎
        ai->setNetworkTimeoutMs(200);
        QSignalSpy doneSpy(ai, &AiCopilotPanel::responseCompleted);
        ai->submitPrompt(QStringLiteral("巡检本机状态"));
        QVERIFY(ai->isBusy());
        QTRY_COMPARE_WITH_TIMEOUT(doneSpy.count(), 1, 5000);
        QVERIFY(!ai->isBusy());
        QVERIFY(!ai->latestExtractedCode().code.isEmpty());

        // 3e. 离线流式打字机生成中途手动 stopGeneration()
        ai->setEngineConfig(AiCopilotPanel::EngineMode::OfflineExpert,
                            ai->apiEndpoint(), ai->apiModel(), QString(), false);
        ai->submitPrompt(QStringLiteral("生成达梦数据库巡检脚本"));
        QVERIFY(ai->isBusy());
        ai->stopGeneration();
        QVERIFY(!ai->isBusy());
    }

    // 4. 新窗口重启后自动恢复 AI 引擎非敏感配置，且验证自定义脚本进程组回收、输出限流与动态分类
    {
        auto platform = std::make_unique<PlatformServices>(paths);
        ToolRegistry registry;
        QVERIFY(registerBuiltinTools(registry));
        MainWindow w(std::move(platform), std::move(registry), nullptr, QStringLiteral("custom-scripts"));
        QCOMPARE(w.aiCopilotPanel()->apiModel(), QStringLiteral("qwen2.5-coder:14b"));

        auto *csPage = qobject_cast<CustomScriptsPage *>(w.currentView()->pageWidget(0));
        QVERIFY(csPage);

        // 4a. 动态分类过滤自动收录「AI 生成」与自定义新分类
        CustomScriptItem customCatItem;
        customCatItem.name = QStringLiteral("超量输出限流验证");
        customCatItem.category = QStringLiteral("专项压测");
        customCatItem.interpreter = QStringLiteral("python3");
        customCatItem.scriptContent = QStringLiteral("print('A' * 600000)\n");
        csPage->addScript(customCatItem, true);

        auto *catFilter = csPage->findChild<QComboBox *>(QStringLiteral("customScripts.catFilter"));
        QVERIFY(catFilter);
        QVERIFY(catFilter->findText(QStringLiteral("AI 生成")) >= 0);
        QVERIFY(catFilter->findText(QStringLiteral("专项压测")) >= 0);

        // 4b. > 512 KB 超量输出自动触发限流保护且不卡死进程结束
        QSignalSpy finSpy(csPage, &CustomScriptsPage::scriptFinished);
        QVERIFY(csPage->runCurrentScript());
        QTRY_COMPARE_WITH_TIMEOUT(finSpy.count(), 1, 8000);
        QCOMPARE(csPage->lastRunStatus(), QStringLiteral("成功"));
        QVERIFY(csPage->currentOutputText().contains(QStringLiteral("[保护机制]")));

#ifdef Q_OS_UNIX
        // 4c. Unix 独立进程组整树回收验证：停止父脚本时派生的 sleep 子进程一并终止，无孤儿残留
        const QString pidFile = dir.filePath(QStringLiteral("child_sleep.pid"));
        CustomScriptItem treeItem;
        treeItem.name = QStringLiteral("子进程树回收验证");
        treeItem.interpreter = QStringLiteral("bash");
        treeItem.scriptContent = QStringLiteral(
            "sleep 30 &\n"
            "CHILD=$!\n"
            "echo \"${CHILD}\" > '%1'\n"
            "echo \"spawned:${CHILD}\"\n"
            "wait \"${CHILD}\"\n").arg(pidFile);
        csPage->addScript(treeItem, true);

        finSpy.clear();
        QVERIFY(csPage->runCurrentScript());
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo(pidFile).size() > 0, 4000);
        QFile pf(pidFile);
        QVERIFY(pf.open(QIODevice::ReadOnly));
        const qint64 childPid = pf.readAll().trimmed().toLongLong();
        QVERIFY(childPid > 1);

        csPage->stopCurrentScript();
        QTRY_COMPARE_WITH_TIMEOUT(finSpy.count(), 1, 5000);
        QCOMPARE(csPage->lastRunStatus(), QStringLiteral("已取消"));
        QTRY_VERIFY_WITH_TIMEOUT(::kill(static_cast<pid_t>(childPid), 0) != 0, 3000);
#endif

        // 4d. 自定义环境变量透传、敏感值脱敏、JSON 清单批量导入与报错一键 AI 上下文诊断闭环
        CustomScriptItem envErrItem;
        envErrItem.name = QStringLiteral("环境与AI诊断验证");
        envErrItem.interpreter = QStringLiteral("bash");
        envErrItem.envVars = QStringLiteral("TW_ENV_CHECK=kylin2026;API_SECRET=topsecret999");
        envErrItem.scriptContent = QStringLiteral(
            "echo \"env=$TW_ENV_CHECK\"\n"
            "echo \"boom_stderr_marker_42\" >&2\n"
            "exit 2\n");
        csPage->addScript(envErrItem, true);

        finSpy.clear();
        QVERIFY(csPage->runCurrentScript());
        QTRY_COMPARE_WITH_TIMEOUT(finSpy.count(), 1, 5000);
        QCOMPARE(csPage->lastExitCode(), 2);
        QVERIFY(csPage->currentOutputText().contains(QStringLiteral("env=kylin2026")));

        const QString ctx = csPage->aiContextSummary();
        QVERIFY(ctx.contains(QStringLiteral("TW_ENV_CHECK=kylin2026")));
        QVERIFY(ctx.contains(QStringLiteral("API_SECRET=***")));
        QVERIFY(!ctx.contains(QStringLiteral("topsecret999")));
        QVERIFY(ctx.contains(QStringLiteral("boom_stderr_marker_42")));

        // JSON 清单合并导入（不覆盖已有脚本，冲突 ID 自动重分配）
        const QString jsonListPath = dir.filePath(QStringLiteral("team_scripts.json"));
        {
            QFile jf(jsonListPath);
            QVERIFY(jf.open(QIODevice::WriteOnly | QIODevice::Truncate));
            jf.write(R"({"version":1,"scripts":[{"id":"dup-id","name":"团队巡检A","category":"团队共享","interpreter":"bash","scriptContent":"echo A\n"},{"id":"dup-id","name":"团队巡检B","category":"团队共享","interpreter":"python3","scriptContent":"print('B')\n"}]})");
        }
        const int beforeCount = csPage->scriptCount();
        QString impErr;
        QCOMPARE(csPage->importScriptsJsonFile(jsonListPath, &impErr), 2);
        QCOMPARE(csPage->scriptCount(), beforeCount + 2);

        // 报错后点击「✦ AI 诊断」，自动唤起 AI 副驾并携带实时上下文完成诊断
        w.aiCopilotPanel()->setEngineConfig(AiCopilotPanel::EngineMode::OfflineExpert,
                                            w.aiCopilotPanel()->apiEndpoint(),
                                            w.aiCopilotPanel()->apiModel(), QString(), false);
        QSignalSpy diagSpy(w.aiCopilotPanel(), &AiCopilotPanel::responseCompleted);
        auto *diagBtn = csPage->findChild<QPushButton *>(QStringLiteral("customScripts.aiDiagnoseBtn"));
        QVERIFY(diagBtn && diagBtn->isEnabled());
        diagBtn->click();
        QVERIFY(w.isAiCopilotVisible());
        QTRY_COMPARE_WITH_TIMEOUT(diagSpy.count(), 1, 5000);
        QVERIFY(!w.aiCopilotPanel()->latestExtractedCode().code.isEmpty());
    }
}

void UiTests::v200_darkThemeSecurityPersistenceAndAiContext()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString dataRoot = dir.filePath(QStringLiteral("data"));

    // 1. 暗色主题下文件对比与平台部署配色动态联动 + 核心 4 工具 AI 上下文摘要 + 暗色实机截屏
    {
        auto platform = std::make_unique<PlatformServices>(DataPaths(dataRoot));
        ToolRegistry registry;
        QVERIFY(registerBuiltinTools(registry));
        MainWindow w(std::move(platform), std::move(registry), nullptr, QStringLiteral("compare"));
        w.setAppearance(ThemeMode::Dark, UiDensity::Standard);
        w.resize(1380, 840);
        w.show();
        QTest::qWait(40);

        // 1a. 文本对比暗色/浅色高亮底色亮度断言 + 截屏
        QVERIFY(w.selectPageById(QStringLiteral("text")));
        auto *textPage = qobject_cast<TextComparePage *>(
            w.currentView()->pageWidget(w.currentView()->indexOfPage(QStringLiteral("text"))));
        QVERIFY(textPage);
        textPage->loadSample();
        QTest::qWait(30);

        auto hasHighlightInLightnessRange = [](QWidget *parent, int minL, int maxL) {
            const auto edits = parent->findChildren<QPlainTextEdit *>();
            for (const QPlainTextEdit *ed : edits) {
                for (const QTextEdit::ExtraSelection &sel : ed->extraSelections()) {
                    const QColor bg = sel.format.background().color();
                    if (bg.isValid() && bg.alpha() > 0 && bg.lightness() >= minL && bg.lightness() <= maxL)
                        return true;
                }
            }
            return false;
        };
        QVERIFY(hasHighlightInLightnessRange(textPage, 5, 115));
        shot(&w, QStringLiteral("ai-nextgen-compare-dark"));

        const QString compareCtx = w.toolHost()->toolContextSummary(w.currentToolIndex());
        QVERIFY(compareCtx.contains(QStringLiteral("文本比较")));
        QVERIFY(compareCtx.contains(QStringLiteral("差异统计")));

        // 动态切浅色再切回暗色，验证 CompareTool::themeChanged() 实时重绘高亮
        w.setAppearance(ThemeMode::Light, UiDensity::Standard);
        QTest::qWait(20);
        QVERIFY(hasHighlightInLightnessRange(textPage, 175, 252));
        w.setAppearance(ThemeMode::Dark, UiDensity::Standard);
        QTest::qWait(20);
        QVERIFY(hasHighlightInLightnessRange(textPage, 5, 115));

        // 1b. 三方合并暗色冲突高亮 + AI 上下文感知
        QVERIFY(w.selectPageById(QStringLiteral("merge")));
        auto *mergePage = qobject_cast<ThreeWayMergePage *>(
            w.currentView()->pageWidget(w.currentView()->indexOfPage(QStringLiteral("merge"))));
        QVERIFY(mergePage);
        mergePage->loadSample();
        QTest::qWait(20);
        QVERIFY(hasHighlightInLightnessRange(mergePage, 5, 115));
        const QString mergeCtx = w.toolHost()->toolContextSummary(w.currentToolIndex());
        QVERIFY(mergeCtx.contains(QStringLiteral("三方合并")));
        QVERIFY(mergeCtx.contains(QStringLiteral("冲突")));

        // 1c. 平台部署暗色主题流程图 + 执行后 AI 上下文感知 + 暗色实机截屏
        QVERIFY(w.selectToolById(QStringLiteral("deploy")));
        auto *cfgPage = qobject_cast<DeployConfigPage *>(w.currentView()->pageWidget(0));
        auto *execPage = qobject_cast<DeployExecutePage *>(w.currentView()->pageWidget(1));
        QVERIFY(cfgPage && execPage);
        QVERIFY(cfgPage->loadSamplePlan());
        QVERIFY(w.selectPageById(QStringLiteral("execute")));
        execPage->executeFullSyncForTest();
        QTest::qWait(40);
        shot(&w, QStringLiteral("ai-nextgen-deploy-dark"));

        const QString deployCtx = w.toolHost()->toolContextSummary(w.currentToolIndex());
        QVERIFY(deployCtx.contains(QStringLiteral("当前部署方案")));
        QVERIFY(deployCtx.contains(QStringLiteral("执行状态")));

        // 1d. 崩溃分析示例加载 + AI 上下文感知
        QVERIFY(w.selectToolById(QStringLiteral("core-analyze-high")));
        QWidget *corePage = w.currentView()->pageWidget(0);
        auto *coreSampleBtn = corePage->findChild<QPushButton *>(QStringLiteral("sampleButton"));
        QVERIFY(coreSampleBtn);
        coreSampleBtn->click();
        const QString coreCtx = w.toolHost()->toolContextSummary(w.currentToolIndex());
        QVERIFY(coreCtx.contains(QStringLiteral("SIGSEGV")));
        QVERIFY(coreCtx.contains(QStringLiteral("TelemetryRouter::dispatchFrame")));

        // 1e. 参数检查示例 + 敏感密码字段脱敏 AI 上下文感知
        QVERIFY(w.selectToolById(QStringLiteral("param-check-high")));
        auto *paramPage = qobject_cast<HighCheckPage *>(w.currentView()->pageWidget(0));
        QVERIFY(paramPage);
        paramPage->editSourceText(QStringLiteral(
            "{\n"
            "  \"service\": \"nusp-gw\",\n"
            "  \"db_password\": \"SuperSecret_PW_999\",\n"
            "  \"port\": 15000\n"
            "}\n"));
        const QString paramCtx = w.toolHost()->toolContextSummary(w.currentToolIndex());
        QVERIFY(paramCtx.contains(QStringLiteral("JSON")));
        QVERIFY(paramCtx.contains(QStringLiteral("<REDACTED>")));
        QVERIFY(!paramCtx.contains(QStringLiteral("SuperSecret_PW_999")));

        // 触发语法错误定位高亮后动态切换浅色/暗色，验证 ParamCheckHighTool::themeChanged() 实时重绘
        paramPage->editSourceText(QStringLiteral("{\n  \"broken\": [1, 2,\n}\n"));
        QVERIFY(!paramPage->parseError().isEmpty());
        w.setAppearance(ThemeMode::Light, UiDensity::Standard);
        w.setAppearance(ThemeMode::Dark, UiDensity::Standard);

        // 1f. 筛选去重示例加载 + AI 上下文感知（至此 7/7 核心业务工具 100% 接入）
        QVERIFY(w.selectToolById(QStringLiteral("filter-unique-high")));
        QWidget *filterPage = w.currentView()->pageWidget(0);
        auto *filterSampleBtn = filterPage->findChild<QPushButton *>(QStringLiteral("highFilter.sample"));
        QVERIFY(filterSampleBtn);
        filterSampleBtn->click();
        const QString filterCtx = w.toolHost()->toolContextSummary(w.currentToolIndex());
        QVERIFY(filterCtx.contains(QStringLiteral("当前筛选目录")));
        QVERIFY(filterCtx.contains(QStringLiteral("扫描统计")));
        QVERIFY(filterCtx.contains(QStringLiteral("命中文件摘录")));
    }

    // 2. 自定义脚本切行/退出自动落盘 + history.json(0600) 持久化 + MainWindow 分屏与 AI 副驾状态恢复
    const QString persistRoot = dir.filePath(QStringLiteral("persist_data"));
    QString id1;
    QString id2;
    {
        auto platform = std::make_unique<PlatformServices>(DataPaths(persistRoot));
        ToolRegistry registry;
        QVERIFY(registerBuiltinTools(registry));
        MainWindow w(std::move(platform), std::move(registry), nullptr, QStringLiteral("custom-scripts"));
        w.resize(1380, 840);
        w.show();

        auto *csPage = qobject_cast<CustomScriptsPage *>(w.currentView()->pageWidget(0));
        QVERIFY(csPage);
        CustomScriptItem s1;
        s1.name = QStringLiteral("脚本一");
        s1.interpreter = QStringLiteral("sh");
        s1.scriptContent = QStringLiteral("echo initial_1\n");
        id1 = csPage->addScript(s1, true);

        CustomScriptItem s2;
        s2.name = QStringLiteral("脚本二");
        s2.interpreter = QStringLiteral("sh");
        s2.scriptContent = QStringLiteral("echo initial_2\n");
        id2 = csPage->addScript(s2, true);

        // 选中脚本一，直接编辑正文但不点保存，切到脚本二触发自动落盘
        QVERIFY(csPage->selectScriptById(id1));
        auto *editor = csPage->findChild<QPlainTextEdit *>(QStringLiteral("customScripts.scriptEditor"));
        QVERIFY(editor);
        editor->setPlainText(QStringLiteral("echo autosaved_on_switch\n"));
        QVERIFY(csPage->selectScriptById(id2));

        // 编辑脚本二但不点保存，直接跑一次脚本二留下历史记录，然后依赖关闭 shutdown() 自动落盘
        editor->setPlainText(QStringLiteral("echo autosaved_on_shutdown\n"));
        QSignalSpy finSpy(csPage, &CustomScriptsPage::scriptFinished);
        QVERIFY(csPage->runCurrentScript());
        QTRY_COMPARE_WITH_TIMEOUT(finSpy.count(), 1, 5000);
        QCOMPARE(csPage->historyCount(), 1);

        // 打开分屏与 AI 副驾并验证退出保存
        QVERIFY(w.openSplitToolById(QStringLiteral("compare")));
        w.setAiCopilotVisible(true);
        QVERIFY(w.saveSessionState());
    }

    // 校验 history.json 权限为 0600（无 group/other 位）
    const QString histFile = persistRoot + QStringLiteral("/tools/custom-scripts/history.json");
    QVERIFY(QFileInfo::exists(histFile));
#ifdef Q_OS_UNIX
    constexpr QFileDevice::Permissions forbidden =
        QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ExeGroup
        | QFileDevice::ReadOther | QFileDevice::WriteOther | QFileDevice::ExeOther;
    QCOMPARE(QFileInfo(histFile).permissions() & forbidden, QFileDevice::Permissions());
#endif

    // 重建窗口恢复会话：验证分屏、AI 副驾、脚本未点击保存的修改与历史记录全部保留
    {
        auto platform = std::make_unique<PlatformServices>(DataPaths(persistRoot));
        ToolRegistry registry;
        QVERIFY(registerBuiltinTools(registry));
        MainWindow w2(std::move(platform), std::move(registry));
        w2.resize(1380, 840);
        w2.show();
        QVERIFY(w2.loadSessionState(false, true));

        QCOMPARE(w2.currentToolId(), QStringLiteral("custom-scripts"));
        QCOMPARE(w2.splitToolId(), QStringLiteral("compare"));
        QVERIFY(w2.isAiCopilotVisible());

        auto *csPage2 = qobject_cast<CustomScriptsPage *>(w2.currentView()->pageWidget(0));
        QVERIFY(csPage2);
        QCOMPARE(csPage2->historyCount(), 1);

        auto *editor2 = csPage2->findChild<QPlainTextEdit *>(QStringLiteral("customScripts.scriptEditor"));
        QVERIFY(editor2);
        QVERIFY(csPage2->selectScriptById(id1));
        QVERIFY(editor2->toPlainText().contains(QStringLiteral("autosaved_on_switch")));
        QVERIFY(csPage2->selectScriptById(id2));
        QVERIFY(editor2->toPlainText().contains(QStringLiteral("autosaved_on_shutdown")));
    }

#ifdef Q_OS_UNIX
    // 3. 自定义 DB CLI 模板明文密码防泄露：/bin/sh -c 参数不出现明文密码，子进程通过 $DB_PASSWORD 获取且日志脱敏
    {
        const QString sqlScript = dir.filePath(QStringLiteral("probe.sql"));
        {
            QFile f(sqlScript);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("SELECT 1;\n");
        }
        const QString cmdCaptureFile = dir.filePath(QStringLiteral("sh_argv.txt"));
        dep::DbConnectionProfile prof;
        prof.id = QStringLiteral("custom1");
        prof.name = QStringLiteral("自定义 CLI 安全验证");
        prof.engine = dep::DbEngineType::CustomCli;
        prof.password = QStringLiteral("S3cr3tPwd_9988");
        prof.customCommandTemplate = QStringLiteral(
            "ps -p $$ -o args= > '%1' && "
            "test \"$DB_PASSWORD\" = 'S3cr3t''Pwd_9988' && "
            "test '{password}' = 'S3cr3t''Pwd_9988' && "
            "echo \"PRINT_SECRET:$DB_PASSWORD\" && cat {script}")
            .arg(cmdCaptureFile);

        dep::DeployStep sqlStep;
        sqlStep.id = QStringLiteral("sql-sec");
        sqlStep.name = QStringLiteral("自定义CLI密码保护");
        sqlStep.type = dep::StepType::ExecuteSql;
        sqlStep.dbProfileId = prof.id;
        dep::SqlScriptItem item;
        item.enabled = true;
        item.path = sqlScript;
        sqlStep.sqlScripts.append(item);

        const dep::StepExecutionRecord rec = dep::executeStep(
            sqlStep, 0, QString(), dir.filePath(QStringLiteral("bk")), {}, {},
            QStringLiteral("1.1"), QStringLiteral("DB"), QStringLiteral("DB"),
            true, {}, {prof});
        QVERIFY2(rec.state == dep::StepRunState::Success, qPrintable(rec.errorMessage));
        // 日志输出中明文密码必须被脱敏
        const QString joinedLogs = rec.logs.join(QLatin1Char('\n'));
        QVERIFY(!joinedLogs.contains(QStringLiteral("S3cr3tPwd_9988")));
        QVERIFY(!rec.summary.contains(QStringLiteral("S3cr3tPwd_9988")));
        // /bin/sh -c 命令行参数中也不允许包含明文密码
        QFile cap(cmdCaptureFile);
        if (cap.open(QIODevice::ReadOnly)) {
            const QString argvLine = QString::fromUtf8(cap.readAll());
            QVERIFY2(!argvLine.contains(QStringLiteral("S3cr3tPwd_9988")), qPrintable(argvLine));
        }
    }

    // 4. .zip 压缩包符号链接 Zip-Slip 对称校验：包内合法相对软链放行，逃逸包外软链拦截
    if (!QStandardPaths::findExecutable(QStringLiteral("zip")).isEmpty()
        && !QStandardPaths::findExecutable(QStringLiteral("unzip")).isEmpty()) {
        const QString okZipDir = dir.filePath(QStringLiteral("ok_zip_pkg"));
        QVERIFY(QDir().mkpath(okZipDir + QStringLiteral("/lib")));
        {
            QFile f(okZipDir + QStringLiteral("/lib/liba.so.1"));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("elf");
        }
        QVERIFY(QFile::link(QStringLiteral("liba.so.1"), okZipDir + QStringLiteral("/lib/liba.so")));
        const QString okZip = dir.filePath(QStringLiteral("ok.zip"));
        {
            QProcess zp;
            zp.setWorkingDirectory(okZipDir);
            zp.start(QStringLiteral("zip"), {QStringLiteral("-ryq"), okZip, QStringLiteral(".")});
            QVERIFY(zp.waitForFinished(10000));
            QCOMPARE(zp.exitCode(), 0);
        }
        QStringList okZipEntries;
        QString zipErr;
        QVERIFY2(dep::listArchiveEntries(okZip, &okZipEntries, &zipErr), qPrintable(zipErr));

        const QString badZipDir = dir.filePath(QStringLiteral("bad_zip_pkg"));
        QVERIFY(QDir().mkpath(badZipDir));
        QVERIFY(QFile::link(QStringLiteral("../../etc/passwd"), badZipDir + QStringLiteral("/escape_link")));
        const QString badZip = dir.filePath(QStringLiteral("bad.zip"));
        {
            QProcess zp;
            zp.setWorkingDirectory(badZipDir);
            zp.start(QStringLiteral("zip"), {QStringLiteral("-ryq"), badZip, QStringLiteral(".")});
            QVERIFY(zp.waitForFinished(10000));
            QCOMPARE(zp.exitCode(), 0);
        }
        QStringList badZipEntries;
        zipErr.clear();
        QVERIFY(!dep::listArchiveEntries(badZip, &badZipEntries, &zipErr));
        QVERIFY2(zipErr.contains(QStringLiteral("符号链接")), qPrintable(zipErr));
    }
#endif
}

QTEST_MAIN(UiTests)
#include "ui_tests.moc"
