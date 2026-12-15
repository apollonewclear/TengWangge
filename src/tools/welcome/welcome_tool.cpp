#include "tools/welcome/welcome_tool.h"

#include "core/app_info.h"
#include "shell/frozen_views.h"
#include "shell/icon_factory.h"
#include "shell/page_chrome.h"
#include "shell/theme.h"

#include <QBrush>
#include <QFile>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QSplitter>
#include <QStorageInfo>
#include <QSysInfo>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTimer>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>

#include <cmath>

namespace tw {
namespace {

struct OverviewRow
{
    QString category;
    QString code;
    QString cnName;
    QString enName;
    QString flagText;
    bool flagOk = true;
    QString detail;
    QString jumpToolId;
    QString jumpPageId;
};

QTableWidgetItem *makeCell(const QString &text, Qt::Alignment align = Qt::AlignLeft | Qt::AlignVCenter)
{
    auto *item = new QTableWidgetItem(text);
    item->setTextAlignment(static_cast<int>(align));
    return item;
}

QWidget *makeOverviewPage(const ToolServices &services, const QString &dataDir,
                          const QString &dataDirError,
                          std::vector<std::function<void()>> *themeCallbacks)
{
    auto *page = new QWidget;
    auto *rootLayout = new QVBoxLayout(page);
    rootLayout->setContentsMargins(8, 6, 8, 4);
    rootLayout->setSpacing(0);

    QSplitter *splitter = ui::makeSplitter(Qt::Horizontal, page);

    // 左侧：树形分类导航（对齐参考图左侧树形对象导航面板）
    auto *leftPane = new QWidget;
    auto *leftLayout = new QVBoxLayout(leftPane);
    leftLayout->setContentsMargins(0, 0, 4, 0);
    leftLayout->setSpacing(4);
    leftLayout->addWidget(ui::makeLabel(QStringLiteral("模块与规范导航"), "paneTitle"));

    auto *tree = new QTreeWidget;
    tree->setHeaderHidden(true);
    tree->setIndentation(16);
    tree->setUniformRowHeights(true);
    tree->setAccessibleName(QStringLiteral("模块分类树"));

    auto *allItem = new QTreeWidgetItem(tree, QStringList{QStringLiteral("全部平台对象")});
    allItem->setData(0, Qt::UserRole, QString());

    auto *modGroup = new QTreeWidgetItem(tree, QStringList{QStringLiteral("内置工具模块 (10)")});
    modGroup->setData(0, Qt::UserRole, QStringLiteral("module"));
    auto addModNode = [&](const QString &label, const QString &filterKey) {
        auto *n = new QTreeWidgetItem(modGroup, QStringList{label});
        n->setData(0, Qt::UserRole, filterKey);
    };
    addModNode(QStringLiteral("概览 (welcome)"), QStringLiteral("tool.welcome"));
    addModNode(QStringLiteral("功能导览 (showcase)"), QStringLiteral("tool.showcase"));
    addModNode(QStringLiteral("文件对比 (compare)"), QStringLiteral("tool.compare"));
    addModNode(QStringLiteral("平台部署 (deploy)"), QStringLiteral("tool.deploy"));
    addModNode(QStringLiteral("自定义脚本 (custom-scripts)"), QStringLiteral("tool.custom-scripts"));
    addModNode(QStringLiteral("崩溃分析 (core-analyze-high)"), QStringLiteral("tool.core-analyze-high"));
    addModNode(QStringLiteral("筛选去重 (filter-unique-high)"), QStringLiteral("tool.filter-unique-high"));
    addModNode(QStringLiteral("参数检查 (param-check-high)"), QStringLiteral("tool.param-check-high"));
    addModNode(QStringLiteral("本机信息 (sysinfo)"), QStringLiteral("tool.sysinfo"));
    addModNode(QStringLiteral("任务演示 (task-demo)"), QStringLiteral("tool.task-demo"));

    auto *aiGroup = new QTreeWidgetItem(tree, QStringList{QStringLiteral("AI 生态与开源引擎")});
    aiGroup->setData(0, Qt::UserRole, QStringLiteral("ai"));
    auto *aiCopilotNode = new QTreeWidgetItem(aiGroup, QStringList{QStringLiteral("双引擎 AI 运维副驾")});
    aiCopilotNode->setData(0, Qt::UserRole, QStringLiteral("ai.copilot"));
    auto *aiLibsNode = new QTreeWidgetItem(aiGroup, QStringList{QStringLiteral("第三方开源组件 (MIT)")});
    aiLibsNode->setData(0, Qt::UserRole, QStringLiteral("ai.lib."));

    auto *coreGroup = new QTreeWidgetItem(tree, QStringList{QStringLiteral("平台核心机制")});
    coreGroup->setData(0, Qt::UserRole, QStringLiteral("mechanism"));
    auto *mechApp = new QTreeWidgetItem(coreGroup, QStringList{QStringLiteral("版本与标识")});
    mechApp->setData(0, Qt::UserRole, QStringLiteral("app."));
    auto *mechDir = new QTreeWidgetItem(coreGroup, QStringList{QStringLiteral("隔离数据目录")});
    mechDir->setData(0, Qt::UserRole, QStringLiteral("path.datadir"));
    auto *mechLog = new QTreeWidgetItem(coreGroup, QStringList{QStringLiteral("分屏、Intent 总线与运行态锁")});
    mechLog->setData(0, Qt::UserRole, QStringLiteral("core."));

    tree->expandAll();
    tree->setCurrentItem(allItem);
    leftLayout->addWidget(tree, 1);
    leftPane->setMinimumWidth(185);
    leftPane->setMaximumWidth(260);

    // 右侧：动作按钮栏 + 检索框 + 高密度网格表格
    auto *rightPane = new QWidget;
    auto *rightLayout = new QVBoxLayout(rightPane);
    rightLayout->setContentsMargins(4, 0, 0, 0);
    rightLayout->setSpacing(5);

    QLabel *rightTitle = ui::makeLabel(QStringLiteral("平台配置与模块清单"), "paneTitle");
    rightLayout->addWidget(rightTitle);

    auto *actionBar = new QHBoxLayout;
    actionBar->setContentsMargins(0, 0, 0, 0);
    actionBar->setSpacing(6);

    QPushButton *refreshBtn = ui::makeActionButton(QStringLiteral("刷新"), QStringLiteral("refresh"));
    QPushButton *taskBtn = ui::makeActionButton(QStringLiteral("任务演示"), QStringLiteral("update"));
    QPushButton *sysBtn = ui::makeActionButton(QStringLiteral("本机信息"), QStringLiteral("add"));
    QPushButton *keysBtn = ui::makeActionButton(QStringLiteral("键盘操作"), QStringLiteral("help"));

    auto *searchEdit = new QLineEdit;
    searchEdit->setPlaceholderText(QStringLiteral("检索编码、名称或说明..."));
    searchEdit->setClearButtonEnabled(true);
    searchEdit->setFixedWidth(210);
    searchEdit->setAccessibleName(QStringLiteral("检索平台配置"));

    actionBar->addWidget(refreshBtn);
    actionBar->addWidget(taskBtn);
    actionBar->addWidget(sysBtn);
    actionBar->addWidget(keysBtn);
    actionBar->addStretch(1);
    actionBar->addWidget(searchEdit);
    rightLayout->addLayout(actionBar);

    auto *table = new FrozenColumnTableWidget(2);
    table->setAccessibleName(QStringLiteral("平台对象清单表"));
    ui::configureDataTable(table,
                           {QStringLiteral("序号"),
                            QStringLiteral("对象编码"),
                            QStringLiteral("中文名称"),
                            QStringLiteral("英文标识"),
                            QStringLiteral("有效标志"),
                            QStringLiteral("当前配置 / 机制说明")});
    table->setColumnWidth(0, 52);
    table->setColumnWidth(1, 126);
    table->setColumnWidth(2, 120);
    table->setColumnWidth(3, 125);
    table->setColumnWidth(4, 72);
    table->setColumnWidth(5, 360);
    table->syncFrozenColumns();
    rightLayout->addWidget(table, 1);

    splitter->addWidget(leftPane);
    splitter->addWidget(rightPane);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({210, 920});
    rootLayout->addWidget(splitter, 1);

    const bool dirOk = dataDirError.isEmpty();
    const QVector<OverviewRow> allRows = {
        {QStringLiteral("mechanism"), QStringLiteral("app.name"), QStringLiteral("程序内部名称"),
         AppInfo::internalName(), QStringLiteral("是"), true,
         QStringLiteral("麒麟桌面 AI 次世代可扩展工具箱平台（Qt 5.15 / C++17）"), QString(), QString()},
        {QStringLiteral("mechanism"), QStringLiteral("app.version"), QStringLiteral("平台发布版本"),
         AppInfo::version(), QStringLiteral("是"), true,
         QStringLiteral("Obsidian Aurora AI / Frosted Daylight AI 双主题架构与惰性页面实例化"), QString(), QString()},
        {QStringLiteral("ai"), QStringLiteral("ai.copilot"), QStringLiteral("AI 智能运维副驾"),
         QStringLiteral("AiCopilotPanel"), QStringLiteral("就绪"), true,
         QStringLiteral("内置离线麒麟专家 + 在线 OpenAI/Ollama/DeepSeek SSE 流式双引擎 (Ctrl+J)"), QString(), QString()},
        {QStringLiteral("ai"), QStringLiteral("ai.lib.md4c"), QStringLiteral("Markdown 引擎"),
         QStringLiteral("MD4C (MIT)"), QStringLiteral("就绪"), true,
         QStringLiteral("C99 CommonMark + GFM 表格/代码块解析（开启 MD_FLAG_NOHTML 安全转义）"), QString(), QString()},
        {QStringLiteral("ai"), QStringLiteral("ai.lib.highlighter"), QStringLiteral("多语言语法高亮"),
         QStringLiteral("QSourceHighliter"), QStringLiteral("就绪"), true,
         QStringLiteral("零正则多语言词法高亮，内置 AiCyberDark / AiDaylight 双套霓虹配色"),
         QStringLiteral("custom-scripts"), QStringLiteral("runner")},
        {QStringLiteral("ai"), QStringLiteral("ai.lib.spinner"), QStringLiteral("矢量微加载动效"),
         QStringLiteral("WaitingSpinner"), QStringLiteral("就绪"), true,
         QStringLiteral("平滑抗锯齿旋转指示器，随主题自动切换极光青 / 电光靛蓝主色"), QString(), QString()},
        {QStringLiteral("module"), QStringLiteral("tool.welcome"), QStringLiteral("概览与态势中枢"),
         QStringLiteral("welcome"), QStringLiteral("就绪"), true,
         QStringLiteral("AI 极光指令横幅、三联实时遥测波形、平台配置清单与快捷键速查"),
         QStringLiteral("welcome"), QStringLiteral("overview")},
        {QStringLiteral("module"), QStringLiteral("tool.showcase"), QStringLiteral("功能导览模块"),
         QStringLiteral("showcase"), QStringLiteral("就绪"), true,
         QStringLiteral("7 大章节预生成中文语音解说与麒麟实机图文导览"),
         QStringLiteral("showcase"), QString()},
        {QStringLiteral("module"), QStringLiteral("tool.compare"), QStringLiteral("文件对比模块"),
         QStringLiteral("compare"), QStringLiteral("就绪"), true,
         QStringLiteral("文件夹、文本、INI 语义对比与三方合并，支持跨工具分屏投递"),
         QStringLiteral("compare"), QStringLiteral("text")},
        {QStringLiteral("module"), QStringLiteral("tool.deploy"), QStringLiteral("平台部署模块"),
         QStringLiteral("deploy"), QStringLiteral("就绪"), true,
         QStringLiteral("多级编排、全格式配置改写、达梦/金仓 SQL、哨兵鉴权提权与事务回退"),
         QStringLiteral("deploy"), QString()},
        {QStringLiteral("module"), QStringLiteral("tool.custom-scripts"), QStringLiteral("自定义脚本模块"),
         QStringLiteral("custom-scripts"), QStringLiteral("就绪"), true,
         QStringLiteral("用户自定义 Bash/Python3 功能扩展、进程组回收、流式回显与 AI 一键注入"),
         QStringLiteral("custom-scripts"), QStringLiteral("runner")},
        {QStringLiteral("module"), QStringLiteral("tool.core-analyze-high"), QStringLiteral("崩溃分析模块"),
         QStringLiteral("core-analyze-high"), QStringLiteral("就绪"), true,
         QStringLiteral("四窗格 Linux Core 转储信号、堆栈与寄存器深度剖析"),
         QStringLiteral("core-analyze-high"), QString()},
        {QStringLiteral("module"), QStringLiteral("tool.filter-unique-high"), QStringLiteral("筛选去重模块"),
         QStringLiteral("filter-unique-high"), QStringLiteral("就绪"), true,
         QStringLiteral("目录树关键字极速扫描、状态胶囊展示与二次确认安全清理"),
         QStringLiteral("filter-unique-high"), QString()},
        {QStringLiteral("module"), QStringLiteral("tool.param-check-high"), QStringLiteral("参数检查模块"),
         QStringLiteral("param-check-high"), QStringLiteral("就绪"), true,
         QStringLiteral("JSON / XML / INI 四窗格可视化结构树核验与安全写回"),
         QStringLiteral("param-check-high"), QString()},
        {QStringLiteral("module"), QStringLiteral("tool.sysinfo"), QStringLiteral("本机信息模块"),
         QStringLiteral("sysinfo"), QStringLiteral("就绪"), true,
         QStringLiteral("270° 环形硬件仪表盘与操作系统、内核、存储、网卡参数核对"),
         QStringLiteral("sysinfo"), QStringLiteral("system")},
        {QStringLiteral("module"), QStringLiteral("tool.task-demo"), QStringLiteral("任务演示模块"),
         QStringLiteral("task-demo"), QStringLiteral("就绪"), true,
         QStringLiteral("演示 TaskRunner 独立工作线程、步骤进度与工具级运行态徽章"),
         QStringLiteral("task-demo"), QStringLiteral("run")},
        {QStringLiteral("mechanism"), QStringLiteral("path.datadir"), QStringLiteral("工具隔离目录"),
         QStringLiteral("tools/welcome"), dirOk ? QStringLiteral("0700") : QStringLiteral("异常"), dirOk,
         dirOk ? dataDir : QStringLiteral("不可用：%1").arg(dataDirError), QString(), QString()},
        {QStringLiteral("mechanism"), QStringLiteral("core.split_intent"), QStringLiteral("双栏分屏与 Intent 总线"),
         QStringLiteral("ToolIntent"), QStringLiteral("是"), true,
         QStringLiteral("Ctrl+\\ 左右并排双工具对照，零头文件耦合跨工具投递文本/文件/AI 脚本"),
         QString(), QString()},
        {QStringLiteral("mechanism"), QStringLiteral("core.log"), QStringLiteral("滚动日志落盘"),
         QStringLiteral("LogFileSink"), QStringLiteral("是"), true,
         QStringLiteral("底部常驻消息框实时显示，同时按 0600 权限滚动写入 logs/tengwangge.log"),
         QString(), QString()},
        {QStringLiteral("mechanism"), QStringLiteral("core.navgate"), QStringLiteral("非阻塞工具级运行锁"),
         QStringLiteral("NavigationGate"), QStringLiteral("是"), true,
         QStringLiteral("单工具后台执行时显示琥珀色运行徽章并保护自身页签，不阻塞其他空闲工具"),
         QString(), QString()},
    };

    auto rebuildTable = [table, allRows, tree, searchEdit]() {
        const Theme &theme = Theme::workbench();
        QString filterTag;
        if (const QTreeWidgetItem *cur = tree->currentItem())
            filterTag = cur->data(0, Qt::UserRole).toString();
        const QString keyword = searchEdit->text().trimmed();

        table->setRowCount(0);
        int visibleIdx = 0;
        for (const OverviewRow &r : allRows) {
            if (!filterTag.isEmpty()) {
                const bool matchCat = (r.category == filterTag);
                const bool matchPrefix = r.code.startsWith(filterTag);
                if (!matchCat && !matchPrefix)
                    continue;
            }
            if (!keyword.isEmpty()) {
                const bool hit = r.code.contains(keyword, Qt::CaseInsensitive)
                              || r.cnName.contains(keyword, Qt::CaseInsensitive)
                              || r.enName.contains(keyword, Qt::CaseInsensitive)
                              || r.detail.contains(keyword, Qt::CaseInsensitive);
                if (!hit)
                    continue;
            }
            const int row = visibleIdx++;
            table->insertRow(row);
            table->setRowHeight(row, 26);

            table->setItem(row, 0, makeCell(QString::number(row + 1), Qt::AlignCenter));
            QTableWidgetItem *codeItem = makeCell(r.code);
            codeItem->setForeground(QBrush(theme.primary));
            codeItem->setData(Qt::UserRole, r.jumpToolId);
            codeItem->setData(Qt::UserRole + 1, r.jumpPageId);
            table->setItem(row, 1, codeItem);
            table->setItem(row, 2, makeCell(r.cnName));
            table->setItem(row, 3, makeCell(r.enName));

            QTableWidgetItem *flagItem = makeCell(r.flagText, Qt::AlignCenter);
            flagItem->setForeground(QBrush(r.flagOk ? theme.statusSuccess : theme.danger));
            table->setItem(row, 4, flagItem);
            table->setItem(row, 5, makeCell(r.detail));
        }
        if (table->rowCount() > 0)
            table->selectRow(0);
    };

    rebuildTable();
    if (themeCallbacks)
        themeCallbacks->push_back(rebuildTable);

    QObject::connect(tree, &QTreeWidget::currentItemChanged, page,
                     [rebuildTable, rightTitle](QTreeWidgetItem *current, QTreeWidgetItem *) {
                         if (current)
                             rightTitle->setText(QStringLiteral("平台配置与模块清单 — %1").arg(current->text(0)));
                         rebuildTable();
                     });
    QObject::connect(searchEdit, &QLineEdit::textChanged, page, [rebuildTable](const QString &) {
        rebuildTable();
    });
    QObject::connect(refreshBtn, &QPushButton::clicked, page, [rebuildTable, services]() {
        rebuildTable();
        services.logInfo(QStringLiteral("刷新平台配置与模块清单完成"));
        services.showStatus(StatusState::Success, QStringLiteral("已刷新平台概览清单"));
    });
    QObject::connect(taskBtn, &QPushButton::clicked, page, [services]() {
        services.requestNavigation(QStringLiteral("task-demo"), QStringLiteral("run"));
    });
    QObject::connect(sysBtn, &QPushButton::clicked, page, [services]() {
        services.requestNavigation(QStringLiteral("sysinfo"), QStringLiteral("system"));
    });
    QObject::connect(keysBtn, &QPushButton::clicked, page, [services]() {
        services.requestNavigation(QStringLiteral("welcome"), QStringLiteral("keys"));
    });
    QObject::connect(table, &QTableWidget::cellDoubleClicked, page, [table, services](int row, int) {
        const QTableWidgetItem *codeItem = table->item(row, 1);
        if (!codeItem)
            return;
        const QString targetTool = codeItem->data(Qt::UserRole).toString();
        const QString targetPage = codeItem->data(Qt::UserRole + 1).toString();
        if (!targetTool.isEmpty())
            services.requestNavigation(targetTool, targetPage);
    });

    return page;
}

QWidget *makeKeysPage(std::vector<std::function<void()>> *themeCallbacks)
{
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(8, 6, 8, 4);
    layout->setSpacing(5);

    auto *topRow = new QHBoxLayout;
    topRow->setContentsMargins(0, 0, 0, 0);
    topRow->setSpacing(8);
    topRow->addWidget(ui::makeLabel(QStringLiteral("全局导航与工作台键盘快捷键"), "paneTitle"));
    topRow->addStretch(1);
    auto *searchEdit = new QLineEdit;
    searchEdit->setPlaceholderText(QStringLiteral("检索按键或功能说明..."));
    searchEdit->setClearButtonEnabled(true);
    searchEdit->setFixedWidth(210);
    searchEdit->setAccessibleName(QStringLiteral("检索快捷键"));
    topRow->addWidget(searchEdit);
    layout->addLayout(topRow);

    auto *table = new FrozenColumnTableWidget(2);
    table->setAccessibleName(QStringLiteral("快捷键清单表"));
    ui::configureDataTable(table,
                           {QStringLiteral("序号"),
                            QStringLiteral("编码"),
                            QStringLiteral("快捷键组合"),
                            QStringLiteral("作用范围"),
                            QStringLiteral("锁定态策略"),
                            QStringLiteral("功能说明")});
    table->setColumnWidth(0, 52);
    table->setColumnWidth(1, 120);
    table->setColumnWidth(2, 175);
    table->setColumnWidth(3, 115);
    table->setColumnWidth(4, 96);
    table->setColumnWidth(5, 340);
    table->syncFrozenColumns();
    layout->addWidget(table, 1);

    struct KeyRow
    {
        QString code;
        QString key;
        QString scope;
        QString lockPolicy;
        QString desc;
    };
    const QVector<KeyRow> rows = {
        {QStringLiteral("key.ai.copilot"), QStringLiteral("Ctrl+J"), QStringLiteral("AI 运维副驾"),
         QStringLiteral("始终可用"), QStringLiteral("展开或收起右侧双引擎 AI 智能运维副驾抽屉（支持拖拽调宽）")},
        {QStringLiteral("key.cmd.palette"), QStringLiteral("Ctrl+K"), QStringLiteral("全局命令面板"),
         QStringLiteral("始终可用"), QStringLiteral("呼出悬浮速搜面板：支持拼音首字母搜工具与一键执行全局命令")},
        {QStringLiteral("key.view.split"), QStringLiteral("Ctrl+\\"), QStringLiteral("双栏分屏工作区"),
         QStringLiteral("始终可用"), QStringLiteral("开启或关闭左右双工具并排分屏对照（窄屏三栏同开自动折叠侧栏）")},
        {QStringLiteral("key.theme.toggle"), QStringLiteral("Ctrl+Shift+T"), QStringLiteral("全局外观"),
         QStringLiteral("始终可用"), QStringLiteral("实时切换 Obsidian Aurora 极光暗黑 / Frosted Daylight 极昼浅色主题")},
        {QStringLiteral("key.tool.hub"), QStringLiteral("Ctrl+0"), QStringLiteral("工具中心"),
         QStringLiteral("始终可用"), QStringLiteral("打开或退出按业务分类聚合的「工具中心」卡片总览页")},
        {QStringLiteral("key.sidebar.fold"), QStringLiteral("Ctrl+B"), QStringLiteral("左侧导航栏"),
         QStringLiteral("始终可用"), QStringLiteral("在 188px 展开态与 52px 紧凑图标栏之间平滑折叠切换")},
        {QStringLiteral("key.tool.num"), QStringLiteral("Ctrl+1 … Ctrl+9"), QStringLiteral("左侧导航栏"),
         QStringLiteral("非阻塞自由切换"), QStringLiteral("直接切换到第 N 个工具模块（后台运行中工具保持徽章不阻塞）")},
        {QStringLiteral("key.tool.step"), QStringLiteral("Alt+↑ / Alt+↓"), QStringLiteral("左侧导航栏"),
         QStringLiteral("非阻塞自由切换"), QStringLiteral("切换到上一个 / 下一个工具模块（到头不循环）")},
        {QStringLiteral("key.page.step"), QStringLiteral("Ctrl+PageUp / PageDown"), QStringLiteral("模块页签条"),
         QStringLiteral("本工具忙碌时保护"), QStringLiteral("切换到当前工具的上一页 / 下一页")},
        {QStringLiteral("key.focus.ring"), QStringLiteral("F6"), QStringLiteral("全局无障碍焦点环"),
         QStringLiteral("始终可用"), QStringLiteral("在侧边栏、页签条、主工具、分屏窗格、AI 副驾、消息日志间循环焦点")},
        {QStringLiteral("key.log.toggle"), QStringLiteral("Ctrl+L"), QStringLiteral("底部消息框"),
         QStringLiteral("始终可用"), QStringLiteral("展开或收起底部常驻消息日志框（右键日志可开启筛选栏或导出）")},
        {QStringLiteral("key.help.dialog"), QStringLiteral("F1"), QStringLiteral("全局窗口"),
         QStringLiteral("始终可用"), QStringLiteral("弹出键盘与操作帮助说明窗口")},
    };

    auto populate = [table, rows, searchEdit]() {
        const Theme &theme = Theme::workbench();
        const QString kw = searchEdit->text().trimmed();
        table->setRowCount(0);
        int idx = 0;
        for (const KeyRow &r : rows) {
            if (!kw.isEmpty() && !r.code.contains(kw, Qt::CaseInsensitive)
                && !r.key.contains(kw, Qt::CaseInsensitive)
                && !r.desc.contains(kw, Qt::CaseInsensitive)) {
                continue;
            }
            const int row = idx++;
            table->insertRow(row);
            table->setRowHeight(row, 26);
            table->setItem(row, 0, makeCell(QString::number(row + 1), Qt::AlignCenter));
            QTableWidgetItem *codeCell = makeCell(r.code);
            codeCell->setForeground(QBrush(theme.primary));
            table->setItem(row, 1, codeCell);
            table->setItem(row, 2, makeCell(r.key));
            table->setItem(row, 3, makeCell(r.scope, Qt::AlignCenter));
            table->setItem(row, 4, makeCell(r.lockPolicy, Qt::AlignCenter));
            table->setItem(row, 5, makeCell(r.desc));
        }
        if (table->rowCount() > 0)
            table->selectRow(0);
    };
    populate();
    if (themeCallbacks)
        themeCallbacks->push_back(populate);

    QObject::connect(searchEdit, &QLineEdit::textChanged, page, [populate](const QString &) {
        populate();
    });

    return page;
}

// ============================================================================
// Next-Gen AI Bento Mission Control (Aurora Hero + Live Telemetry Sparklines + Glowing Bento Cards)
// ============================================================================
class AuroraHeroBanner final : public QFrame
{
public:
    explicit AuroraHeroBanner(const ToolServices &services, QWidget *parent = nullptr)
        : QFrame(parent)
        , m_services(services)
    {
        setObjectName(QStringLiteral("auroraHeroBanner"));
        setMinimumHeight(148);
        setMaximumHeight(164);

        auto *lay = new QVBoxLayout(this);
        lay->setContentsMargins(20, 14, 20, 14);
        lay->setSpacing(8);

        auto *topRow = new QHBoxLayout;
        topRow->setSpacing(8);
        m_badge = new QLabel(QStringLiteral("✦ TENGWANGGE AI · NEXT-GEN WORKBENCH v2.0"), this);
        QFont bf = m_badge->font();
        bf.setPixelSize(11);
        bf.setBold(true);
        bf.setLetterSpacing(QFont::AbsoluteSpacing, 0.8);
        m_badge->setFont(bf);

        m_engineInfo = new QLabel(
            QStringLiteral("MD4C ✓ · QSourceHighliter ✓ · Spinner ✓ · SSE LLM ✓"),
            this);
        QFont ef = m_engineInfo->font();
        ef.setPixelSize(11);
        m_engineInfo->setFont(ef);

        topRow->addWidget(m_badge);
        topRow->addStretch(1);
        topRow->addWidget(m_engineInfo);
        lay->addLayout(topRow);

        m_title = new QLabel(QStringLiteral("滕王阁 · AI 智能运维态势中枢"), this);
        QFont tf = m_title->font();
        tf.setPixelSize(19);
        tf.setBold(true);
        m_title->setFont(tf);
        lay->addWidget(m_title);

        auto *promptRow = new QHBoxLayout;
        promptRow->setSpacing(8);
        m_promptEdit = new QLineEdit(this);
        m_promptEdit->setObjectName(QStringLiteral("welcome.aiPromptEdit"));
        m_promptEdit->setPlaceholderText(
            QStringLiteral("✦ 输入自然语言运维意图，例如：生成麒麟高负载进程与监听端口巡检脚本、排查 SIGSEGV 崩溃..."));
        m_promptEdit->setMinimumHeight(32);

        auto *askBtn = new QPushButton(QStringLiteral("✦ 唤起 AI 副驾"), this);
        askBtn->setObjectName(QStringLiteral("welcome.aiAskBtn"));
        askBtn->setProperty("role", QStringLiteral("primary"));
        askBtn->setMinimumHeight(32);
        askBtn->setCursor(Qt::PointingHandCursor);

        promptRow->addWidget(m_promptEdit, 1);
        promptRow->addWidget(askBtn);
        lay->addLayout(promptRow);

        auto *chipRow = new QHBoxLayout;
        chipRow->setSpacing(6);
        auto addChip = [&](const QString &label, const QString &iconKey, const QString &prompt) {
            auto *btn = new QPushButton(label, this);
            btn->setProperty("role", QStringLiteral("aiChip"));
            btn->setCursor(Qt::PointingHandCursor);
            const Theme &t = Theme::workbench();
            btn->setIcon(IconFactory::icon(iconKey, t.primary, t.primary, t.disabledText, t.accent));
            btn->setIconSize(QSize(13, 13));
            connect(btn, &QPushButton::clicked, this, [this, prompt]() { sendPrompt(prompt); });
            chipRow->addWidget(btn);
            m_chips.append({btn, iconKey});
        };
        addChip(QStringLiteral(" 生成系统巡检脚本"), QStringLiteral("script"),
                QStringLiteral("请帮我生成一份麒麟操作系统 CPU/内存/磁盘/僵尸进程全量巡检 Bash 脚本"));
        addChip(QStringLiteral(" 诊断 SIGSEGV 崩溃"), QStringLiteral("core-analyze"),
                QStringLiteral("帮我梳理 Linux C++ 服务发生 SIGSEGV 空指针崩溃的标准排障步骤与 gdb 脚本"));
        addChip(QStringLiteral(" Python 日志错误聚合"), QStringLiteral("log"),
                QStringLiteral("请生成一段 Python3 脚本，按 ERROR/WARN 关键字统计目录下日志文件的错误分布并输出 JSON"));
        addChip(QStringLiteral(" 达梦/金仓数据库体检"), QStringLiteral("deploy"),
                QStringLiteral("生成一份检查达梦 DM8 与金仓数据库服务端口、连接状态及表空间告警的运维脚本"));
        chipRow->addStretch(1);
        lay->addLayout(chipRow);

        auto triggerInput = [this]() {
            const QString q = m_promptEdit->text().trimmed();
            sendPrompt(q.isEmpty()
                           ? QStringLiteral("请帮我生成一份麒麟操作系统 CPU/内存/磁盘/僵尸进程全量巡检 Bash 脚本")
                           : q);
            m_promptEdit->clear();
        };
        connect(askBtn, &QPushButton::clicked, this, triggerInput);
        connect(m_promptEdit, &QLineEdit::returnPressed, this, triggerInput);

        // 远程 X11/SSH 会话或显式低动效模式下自动静态渲染极光，避免远程桌面无谓吃带宽/CPU
        const QString disp = qEnvironmentVariable("DISPLAY");
        const bool isRemoteSession = (qEnvironmentVariable("TENGWANGGE_REDUCE_MOTION") == QLatin1String("1"))
                                  || !qEnvironmentVariableIsEmpty("SSH_CONNECTION")
                                  || !qEnvironmentVariableIsEmpty("SSH_CLIENT")
                                  || (!disp.isEmpty() && !disp.startsWith(QLatin1Char(':')));
        if (!isRemoteSession) {
            auto *animTimer = new QTimer(this);
            animTimer->setInterval(160);
            connect(animTimer, &QTimer::timeout, this, [this]() {
                if (isVisible()) {
                    m_phase += 0.14;
                    update();
                }
            });
            animTimer->start();
        }
        refreshLabelColors();
    }

    void refreshLabelColors()
    {
        const Theme &theme = Theme::workbench();
        if (m_badge)
            m_badge->setStyleSheet(QStringLiteral("color: %1;").arg(theme.primary.name()));
        if (m_engineInfo)
            m_engineInfo->setStyleSheet(QStringLiteral("color: %1;").arg(theme.emerald.name()));
        if (m_title)
            m_title->setStyleSheet(QStringLiteral("color: %1;").arg(theme.text.name()));
        for (const auto &c : m_chips) {
            if (c.btn)
                c.btn->setIcon(IconFactory::icon(c.iconKey, theme.primary, theme.primary,
                                                 theme.disabledText, theme.accent));
        }
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        const Theme &theme = Theme::workbench();
        const bool dark = (Theme::activeMode() == ThemeMode::Dark);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        QLinearGradient bg(r.topLeft(), r.bottomRight());
        if (dark) {
            bg.setColorAt(0.0, QColor(0x0B, 0x13, 0x28));
            bg.setColorAt(0.52, QColor(0x13, 0x1D, 0x3A));
            bg.setColorAt(1.0, QColor(0x1E, 0x15, 0x3B));
        } else {
            bg.setColorAt(0.0, QColor(0xEE, 0xF2, 0xFF));
            bg.setColorAt(0.55, QColor(0xE0, 0xE7, 0xFF));
            bg.setColorAt(1.0, QColor(0xF3, 0xE8, 0xFF));
        }
        p.setPen(Qt::NoPen);
        p.setBrush(bg);
        p.drawRoundedRect(r, 12, 12);

        // 裁剪绘制科技点阵坐标网与动态极光能量波带
        QPainterPath clip;
        clip.addRoundedRect(r, 12, 12);
        p.save();
        p.setClipPath(clip);

        QColor dotCol = dark ? QColor(148, 163, 184, 26) : QColor(79, 70, 229, 24);
        p.setBrush(dotCol);
        for (int x = 16; x < width(); x += 22) {
            for (int y = 14; y < height(); y += 22)
                p.drawEllipse(QPointF(x, y), 1.0, 1.0);
        }

        auto drawWave = [&](const QColor &c, double amp, double freq, double phaseOffset, double yRatio) {
            QPainterPath wave;
            const double baseY = height() * yRatio;
            wave.moveTo(0, height());
            wave.lineTo(0, baseY);
            for (int x = 0; x <= width(); x += 12) {
                const double y = baseY + std::sin(x * freq + m_phase + phaseOffset) * amp;
                wave.lineTo(x, y);
            }
            wave.lineTo(width(), height());
            wave.closeSubpath();
            QLinearGradient wg(0, baseY - amp, 0, height());
            QColor topC = c;
            topC.setAlpha(dark ? 46 : 30);
            QColor botC = c;
            botC.setAlpha(4);
            wg.setColorAt(0.0, topC);
            wg.setColorAt(1.0, botC);
            p.setBrush(wg);
            p.drawPath(wave);
        };
        drawWave(theme.primary, 14.0, 0.011, 0.0, 0.56);
        drawWave(theme.accent, 11.0, 0.015, 1.9, 0.68);
        p.restore();

        // 霓虹渐变细边
        QLinearGradient rim(r.topLeft(), r.topRight());
        QColor c1 = theme.primary;
        c1.setAlpha(dark ? 170 : 130);
        QColor c2 = theme.accent;
        c2.setAlpha(dark ? 170 : 130);
        rim.setColorAt(0.0, c1);
        rim.setColorAt(1.0, c2);
        p.setPen(QPen(QBrush(rim), 1.2));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r, 12, 12);
    }

private:
    void sendPrompt(const QString &prompt)
    {
        QVariantMap payload;
        payload.insert(QStringLiteral("prompt"), prompt);
        m_services.dispatchIntent(QStringLiteral("ai-copilot"), QStringLiteral("ai.ask"), payload, false);
    }

    struct ChipEntry { QPushButton *btn = nullptr; QString iconKey; };
    ToolServices m_services;
    QLabel *m_badge = nullptr;
    QLabel *m_engineInfo = nullptr;
    QLabel *m_title = nullptr;
    QLineEdit *m_promptEdit = nullptr;
    QVector<ChipEntry> m_chips;
    double m_phase = 0.0;
};

class SparklineBentoCard final : public QWidget
{
public:
    SparklineBentoCard(const QString &title, const QColor &accentColor, QWidget *parent = nullptr)
        : QWidget(parent)
        , m_title(title)
        , m_accent(accentColor)
    {
        setMinimumHeight(98);
        setMaximumHeight(112);
    }

    void pushSample(double percent, const QString &headline, const QString &subtitle)
    {
        const double clamped = qBound(0.0, percent, 100.0);
        if (m_samples.isEmpty()) {
            // 首次采样以真实测得值建立平缓初始基线，绝不伪造正弦波动数据
            for (int i = 0; i < 8; ++i)
                m_samples.append(clamped);
        } else {
            m_samples.append(clamped);
        }
        while (m_samples.size() > 36)
            m_samples.removeFirst();
        m_percent = clamped;
        m_headline = headline;
        m_subtitle = subtitle;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        const Theme &theme = Theme::workbench();
        const bool dark = (Theme::activeMode() == ThemeMode::Dark);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        p.setPen(QPen(theme.border, 1.0));
        p.setBrush(theme.panel);
        p.drawRoundedRect(r, 10, 10);

        // 顶部柔和发光色带
        QColor topGlow = m_accent;
        topGlow.setAlpha(dark ? 160 : 120);
        p.setPen(QPen(topGlow, 2.0));
        p.drawLine(QPointF(r.left() + 12, r.top() + 1), QPointF(r.left() + 64, r.top() + 1));

        // 标题与实时数值
        QFont titleF = font();
        titleF.setPixelSize(12);
        titleF.setBold(true);
        p.setFont(titleF);
        p.setPen(theme.textMuted);
        p.drawText(QRectF(14, 10, width() - 28, 18), Qt::AlignLeft | Qt::AlignVCenter, m_title);

        QFont valF = font();
        valF.setPixelSize(21);
        valF.setBold(true);
        p.setFont(valF);
        p.setPen(theme.text);
        p.drawText(QRectF(14, 30, 130, 28), Qt::AlignLeft | Qt::AlignVCenter,
                   m_headline.isEmpty() ? QStringLiteral("%1%").arg(qRound(m_percent)) : m_headline);

        QFont subF = font();
        subF.setPixelSize(11);
        p.setFont(subF);
        p.setPen(theme.textMuted);
        p.drawText(QRectF(14, 62, width() * 0.52, 24), Qt::AlignLeft | Qt::AlignVCenter, m_subtitle);

        // 右半区：40 点平滑面积波形图 + 发光端点
        if (m_samples.size() >= 2) {
            const QRectF chart(width() * 0.46, 22, width() * 0.50, height() - 34);
            QPainterPath linePath;
            QPainterPath areaPath;
            const int n = m_samples.size();
            QPointF lastPt;
            for (int i = 0; i < n; ++i) {
                const double x = chart.left() + (chart.width() * i) / (n - 1);
                const double norm = qBound(0.04, m_samples.at(i) / 100.0, 0.96);
                const double y = chart.bottom() - norm * chart.height();
                const QPointF pt(x, y);
                if (i == 0) {
                    linePath.moveTo(pt);
                    areaPath.moveTo(chart.left(), chart.bottom());
                    areaPath.lineTo(pt);
                } else {
                    linePath.lineTo(pt);
                    areaPath.lineTo(pt);
                }
                lastPt = pt;
            }
            areaPath.lineTo(chart.right(), chart.bottom());
            areaPath.closeSubpath();

            QLinearGradient fillGrad(0, chart.top(), 0, chart.bottom());
            QColor cTop = m_accent;
            cTop.setAlpha(dark ? 85 : 55);
            QColor cBot = m_accent;
            cBot.setAlpha(4);
            fillGrad.setColorAt(0.0, cTop);
            fillGrad.setColorAt(1.0, cBot);
            p.setPen(Qt::NoPen);
            p.setBrush(fillGrad);
            p.drawPath(areaPath);

            p.setPen(QPen(m_accent, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(Qt::NoBrush);
            p.drawPath(linePath);

            QColor halo = m_accent;
            halo.setAlpha(90);
            p.setPen(Qt::NoPen);
            p.setBrush(halo);
            p.drawEllipse(lastPt, 6.0, 6.0);
            p.setBrush(m_accent);
            p.drawEllipse(lastPt, 2.8, 2.8);
        }
    }

private:
    QString m_title;
    QColor m_accent;
    QVector<double> m_samples;
    double m_percent = 24.0;
    QString m_headline;
    QString m_subtitle;
};

class BentoModuleCard final : public QWidget
{
public:
    BentoModuleCard(const QString &toolId, const QString &title, const QString &category,
                    const QString &summary, const QString &iconKey,
                    const ToolServices &services, QWidget *parent = nullptr)
        : QWidget(parent)
        , m_toolId(toolId)
        , m_title(title)
        , m_category(category)
        , m_summary(summary)
        , m_iconKey(iconKey)
        , m_services(services)
    {
        setMinimumHeight(82);
        setMaximumHeight(96);
        setCursor(Qt::PointingHandCursor);
        setMouseTracking(true);
    }

protected:
    void enterEvent(QEvent *) override
    {
        m_hovered = true;
        update();
    }
    void leaveEvent(QEvent *) override
    {
        m_hovered = false;
        update();
    }
    void mousePressEvent(QMouseEvent *e) override
    {
        if (e->button() == Qt::LeftButton) {
            if (m_toolId == QLatin1String("ai-copilot"))
                m_services.dispatchIntent(QStringLiteral("ai-copilot"), QStringLiteral("ai.open"), {}, false);
            else
                m_services.requestNavigation(m_toolId);
        }
    }
    void paintEvent(QPaintEvent *) override
    {
        const Theme &theme = Theme::workbench();
        const bool dark = (Theme::activeMode() == ThemeMode::Dark);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        if (m_hovered) {
            QLinearGradient hg(r.topLeft(), r.bottomRight());
            QColor c1 = theme.selectionSoft;
            QColor c2 = theme.panel;
            hg.setColorAt(0.0, c1);
            hg.setColorAt(1.0, c2);
            p.setBrush(hg);
            p.setPen(QPen(theme.primary, 1.3));
        } else {
            p.setBrush(theme.panel);
            p.setPen(QPen(theme.border, 1.0));
        }
        p.drawRoundedRect(r, 10, 10);

        // 左侧 36x36 发光图标块
        const QRectF iconTile(12, (height() - 36) / 2.0, 36, 36);
        QColor tileBg = m_hovered ? theme.primary : theme.selectionSoft;
        if (m_hovered)
            tileBg.setAlpha(dark ? 45 : 28);
        p.setPen(QPen(theme.borderSoft, 1.0));
        p.setBrush(tileBg);
        p.drawRoundedRect(iconTile, 8, 8);

        const qreal dpr = devicePixelRatioF() > 0 ? devicePixelRatioF() : 2.0;
        const QPixmap pm = IconFactory::pixmap(m_iconKey, 20, theme.primary, dpr, theme.accent);
        p.drawPixmap(qRound(iconTile.left() + 8), qRound(iconTile.top() + 8), pm);

        // 标题 + 分类胶囊
        QFont tf = font();
        tf.setPixelSize(13);
        tf.setBold(true);
        p.setFont(tf);
        p.setPen(theme.text);
        const QFontMetrics tfm(tf);
        const int titleW = tfm.horizontalAdvance(m_title);
        p.drawText(QRectF(58, 13, width() - 130, 20), Qt::AlignLeft | Qt::AlignVCenter, m_title);

        QFont cf = font();
        cf.setPixelSize(10);
        cf.setBold(true);
        p.setFont(cf);
        const QFontMetrics cfm(cf);
        const int pillW = cfm.horizontalAdvance(m_category) + 12;
        const QRectF pillRect(qMin(58 + titleW + 8, width() - pillW - 12), 15, pillW, 16);
        p.setPen(Qt::NoPen);
        QColor pillBg = theme.accent;
        pillBg.setAlpha(dark ? 40 : 24);
        p.setBrush(pillBg);
        p.drawRoundedRect(pillRect, 4, 4);
        p.setPen(theme.accent);
        p.drawText(pillRect, Qt::AlignCenter, m_category);

        // 摘要
        QFont sf = font();
        sf.setPixelSize(11);
        p.setFont(sf);
        p.setPen(theme.textMuted);
        const QFontMetrics sfm(sf);
        p.drawText(QRectF(58, 38, width() - 72, 32), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap,
                   sfm.elidedText(m_summary, Qt::ElideRight, (width() - 72) * 2));
    }

private:
    QString m_toolId;
    QString m_title;
    QString m_category;
    QString m_summary;
    QString m_iconKey;
    ToolServices m_services;
    bool m_hovered = false;
};

QWidget *makeAiMissionControlPage(const ToolServices &services,
                                  std::vector<std::function<void()>> *themeCallbacks)
{
    auto *scroll = new QScrollArea;
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);

    auto *container = new QWidget(scroll);
    auto *root = new QVBoxLayout(container);
    root->setContentsMargins(14, 12, 14, 12);
    root->setSpacing(12);

    // 1. 顶部 AI 极光态势中枢横幅
    auto *hero = new AuroraHeroBanner(services, container);
    root->addWidget(hero);
    if (themeCallbacks) {
        QPointer<AuroraHeroBanner> heroGuard(hero);
        themeCallbacks->push_back([heroGuard]() {
            if (heroGuard)
                heroGuard->refreshLabelColors();
        });
    }

    // 2. 中部三联实时算力/内存/存储波形 Bento 卡片
    auto *telemetryLay = new QHBoxLayout;
    telemetryLay->setSpacing(10);
    auto *cpuCard = new SparklineBentoCard(QStringLiteral("CPU 实时算力态势"), QColor(0x38, 0xBD, 0xF8), container);
    auto *memCard = new SparklineBentoCard(QStringLiteral("物理内存矩阵"), QColor(0xA8, 0x55, 0xF7), container);
    auto *diskCard = new SparklineBentoCard(QStringLiteral("根分区存储吞吐余量"), QColor(0x10, 0xB9, 0x81), container);
    telemetryLay->addWidget(cpuCard, 1);
    telemetryLay->addWidget(memCard, 1);
    telemetryLay->addWidget(diskCard, 1);
    root->addLayout(telemetryLay);

    struct CpuPrev { quint64 total = 0; quint64 idle = 0; };
    auto prevCpu = std::make_shared<CpuPrev>();

    auto sampleMetrics = [cpuCard, memCard, diskCard, prevCpu]() {
        // CPU
        double cpuPct = 18.0;
        QFile statFile(QStringLiteral("/proc/stat"));
        if (statFile.open(QIODevice::ReadOnly)) {
            const QByteArray firstLine = statFile.readLine();
            const QList<QByteArray> parts = firstLine.simplified().split(' ');
            if (parts.size() >= 5 && parts.at(0) == "cpu") {
                quint64 total = 0;
                for (int i = 1; i < parts.size(); ++i)
                    total += parts.at(i).toULongLong();
                const quint64 idle = parts.at(4).toULongLong()
                                     + (parts.size() > 5 ? parts.at(5).toULongLong() : 0ULL);
                if (prevCpu->total > 0 && total > prevCpu->total) {
                    const quint64 dt = total - prevCpu->total;
                    const quint64 di = (idle >= prevCpu->idle) ? (idle - prevCpu->idle) : 0ULL;
                    cpuPct = (dt > di) ? (100.0 * double(dt - di) / double(dt)) : 3.0;
                }
                prevCpu->total = total;
                prevCpu->idle = idle;
            }
        }
        cpuCard->pushSample(cpuPct,
                            QStringLiteral("%1%").arg(qRound(cpuPct)),
                            QStringLiteral("%1 · 实时采样").arg(QSysInfo::currentCpuArchitecture()));

        // Memory
        double memPct = 42.0;
        QString memSub = QStringLiteral("实时物理内存监控");
        QFile memFile(QStringLiteral("/proc/meminfo"));
        if (memFile.open(QIODevice::ReadOnly)) {
            quint64 totalKb = 0;
            quint64 availKb = 0;
            const QStringList lines = QString::fromLatin1(memFile.readAll()).split(QLatin1Char('\n'));
            for (const QString &ln : lines) {
                if (ln.startsWith(QLatin1String("MemTotal:")))
                    totalKb = ln.section(QLatin1Char(' '), 1, -1, QString::SectionSkipEmpty).section(QLatin1Char(' '), 0, 0).toULongLong();
                else if (ln.startsWith(QLatin1String("MemAvailable:")))
                    availKb = ln.section(QLatin1Char(' '), 1, -1, QString::SectionSkipEmpty).section(QLatin1Char(' '), 0, 0).toULongLong();
            }
            if (totalKb > 0) {
                const quint64 usedKb = (availKb < totalKb) ? (totalKb - availKb) : 0;
                memPct = 100.0 * double(usedKb) / double(totalKb);
                memSub = QStringLiteral("%1 / %2 GB")
                             .arg(double(usedKb) / (1024.0 * 1024.0), 0, 'f', 1)
                             .arg(double(totalKb) / (1024.0 * 1024.0), 0, 'f', 1);
            }
        }
        memCard->pushSample(memPct, QStringLiteral("%1%").arg(qRound(memPct)), memSub);

        // Disk
        const QStorageInfo rootDisk(QStringLiteral("/"));
        double diskPct = 35.0;
        QString diskSub = QStringLiteral("根挂载点 /");
        if (rootDisk.isValid() && rootDisk.bytesTotal() > 0) {
            const qint64 used = rootDisk.bytesTotal() - rootDisk.bytesAvailable();
            diskPct = 100.0 * double(used) / double(rootDisk.bytesTotal());
            diskSub = QStringLiteral("%1 / %2 GB")
                          .arg(double(used) / (1024.0 * 1024.0 * 1024.0), 0, 'f', 1)
                          .arg(double(rootDisk.bytesTotal()) / (1024.0 * 1024.0 * 1024.0), 0, 'f', 1);
        }
        diskCard->pushSample(diskPct, QStringLiteral("%1%").arg(qRound(diskPct)), diskSub);
    };
    sampleMetrics();
    auto *metricTimer = new QTimer(container);
    metricTimer->setInterval(1500);
    QObject::connect(metricTimer, &QTimer::timeout, container, [container, sampleMetrics]() {
        if (container->isVisible())
            sampleMetrics();
    });
    metricTimer->start();

    // 3. 底部核心模块 Bento 发光矩阵
    auto *secHeader = new QHBoxLayout;
    auto *secTitle = ui::makeLabel(QStringLiteral("智能工作台模块矩阵（单击直达 · 右键侧栏可分屏对照）"), "paneTitle");
    secHeader->addWidget(secTitle);
    secHeader->addStretch(1);
    root->addLayout(secHeader);

    auto *grid = new QGridLayout;
    grid->setHorizontalSpacing(10);
    grid->setVerticalSpacing(10);

    struct BentoSpec {
        QString id;
        QString title;
        QString cat;
        QString summary;
        QString icon;
    };
    const QVector<BentoSpec> specs = {
        {QStringLiteral("custom-scripts"), QStringLiteral("自定义脚本"), QStringLiteral("AI 联动"),
         QStringLiteral("QSourceHighliter 多语言高亮、异步流式输出与 AI 脚本一键注入"), QStringLiteral("script")},
        {QStringLiteral("deploy"), QStringLiteral("平台部署"), QStringLiteral("核心运维"),
         QStringLiteral("多级编排、全格式配置修改、达梦/金仓 SQL 与事务级回退"), QStringLiteral("deploy")},
        {QStringLiteral("compare"), QStringLiteral("文件对比"), QStringLiteral("分屏搭档"),
         QStringLiteral("并排文本/目录/INI 语义对比与三方合并，支持跨工具一键投递"), QStringLiteral("compare")},
        {QStringLiteral("core-analyze-high"), QStringLiteral("崩溃分析"), QStringLiteral("故障诊断"),
         QStringLiteral("四窗格 Linux core 转储信号与堆栈深度剖析及一键分屏对比"), QStringLiteral("core-analyze")},
        {QStringLiteral("filter-unique-high"), QStringLiteral("筛选去重"), QStringLiteral("数据治理"),
         QStringLiteral("目录树关键字极速扫描、语义状态胶囊与二次确认安全清理"), QStringLiteral("filter-unique")},
        {QStringLiteral("param-check-high"), QStringLiteral("参数检查"), QStringLiteral("配置核验"),
         QStringLiteral("JSON / XML / INI 四窗格可视化结构树校验与安全写回"), QStringLiteral("param-check")},
        {QStringLiteral("sysinfo"), QStringLiteral("本机信息"), QStringLiteral("实时遥测"),
         QStringLiteral("270° 环形硬件仪表盘与内核、存储、网卡精细化巡检"), QStringLiteral("environment")},
        {QStringLiteral("showcase"), QStringLiteral("功能导览"), QStringLiteral("语音演示"),
         QStringLiteral("7 大章节预生成中文语音解说与麒麟实机交互图文导览"), QStringLiteral("showcase")},
        {QStringLiteral("ai-copilot"), QStringLiteral("AI 运维副驾"), QStringLiteral("智能中枢"),
         QStringLiteral("双引擎流式推理、上下文感知报错诊断与一键生成注入脚本 (Ctrl+J)"), QStringLiteral("ai")},
    };

    for (int i = 0; i < specs.size(); ++i) {
        const BentoSpec &s = specs.at(i);
        grid->addWidget(new BentoModuleCard(s.id, s.title, s.cat, s.summary, s.icon, services, container),
                        i / 3, i % 3);
    }
    root->addLayout(grid);
    root->addStretch(1);

    scroll->setWidget(container);
    return scroll;
}

} // namespace

ToolInfo WelcomeTool::info() const
{
    ToolInfo info;
    info.id = QStringLiteral("welcome");
    info.title = QStringLiteral("概览");
    info.summary = QStringLiteral("平台配置总览与键盘操作规范");
    info.iconKey = QStringLiteral("overview");
    info.category = QStringLiteral("平台导航");
    info.keywords = QStringList{QStringLiteral("gl"), QStringLiteral("home"), QStringLiteral("dashboard"),
                                QStringLiteral("首页"), QStringLiteral("欢迎")};
    info.order = 10;
    return info;
}

bool WelcomeTool::initialize(const ToolContext &context, QString *)
{
    m_context = context;
    return true;
}

QVector<ToolPage> WelcomeTool::createPages()
{
    m_themeCallbacks.clear();
    QString error;
    const QString dir = m_context.services.dataDir(&error);

    QVector<ToolPage> pages;
    pages.append({PageInfo{QStringLiteral("overview"), QStringLiteral("AI 态势中枢"),
                           QStringLiteral("AI 智能运维指令栏、实时遥测波形与模块矩阵"), QStringLiteral("ai")},
                  makeAiMissionControlPage(m_context.services, &m_themeCallbacks)});
    pages.append({PageInfo{QStringLiteral("matrix"), QStringLiteral("平台配置清单"),
                           QStringLiteral("模块与平台底层机制清单"), QStringLiteral("overview")},
                  makeOverviewPage(m_context.services, dir, error, &m_themeCallbacks)});
    pages.append({PageInfo{QStringLiteral("keys"), QStringLiteral("键盘操作"),
                           QStringLiteral("导航快捷键一览"), QStringLiteral("info")},
                  makeKeysPage(&m_themeCallbacks)});
    return pages;
}

void WelcomeTool::themeChanged()
{
    for (const auto &cb : m_themeCallbacks) {
        if (cb)
            cb();
    }
}

void WelcomeTool::activated()
{
    m_context.services.showStatus(StatusState::Info, QStringLiteral("欢迎使用%1").arg(AppInfo::productName()));
}

void WelcomeTool::pageActivated(const QString &pageId)
{
    if (pageId == QLatin1String("keys"))
        m_context.services.showStatus(StatusState::Info, QStringLiteral("当前查看：导航与面板键盘快捷键"));
    else
        m_context.services.showStatus(StatusState::Info, QStringLiteral("欢迎使用%1").arg(AppInfo::productName()));
}

} // namespace tw
