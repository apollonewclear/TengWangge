# 架构说明

滕王阁（TengWangge）是“外壳 + 多个工具模块”的桌面工具箱平台。外壳负责导航、状态、日志、
主题和生命周期；工具只负责自己的页面和业务。第一阶段所有工具在编译期接入，不做插件 ABI。

## 1. 分层

```
┌────────────────────────────────────────────────────────────────┐
│ src/app            可执行文件 TengWangge：命令行、组装、启动      │
├────────────────────────────────────────────────────────────────┤
│ src/tools          内置工具（每个工具一个静态库 tw_tool_<名字>） │
│   welcome  showcase  compare  deploy  custom_scripts            │
│   core_analyze_high  filter_unique_high  param_check_high       │
│   task_demo  sysinfo  + builtin_tools.cpp                       │
├────────────────────────────────────────────────────────────────┤
│ src/shell          Qt Widgets/Network 外壳（tengwangge_shell）  │
│   ITool  ToolRegistry  ToolHost  MainWindow  ToolRail  ToolView │
│   AiCopilotPanel  MarkdownRenderer  StatusStrip  LogPanel       │
│   Theme + theme.qss  IconFactory  QuickLauncher  ToolHubView    │
├────────────────────────────────────────────────────────────────┤
│ third_party        外部 MIT 开源组件静态库（tw_third_party）     │
│   md4c (GFM Markdown) · qsourcehighliter · qtwaitingspinner     │
├────────────────────────────────────────────────────────────────┤
│ src/core           只依赖 Qt Core（静态库 tengwangge_core）      │
│   AppInfo  ToolInfo/PageInfo  DataPaths  LogBuffer  LogFileSink  │
│   ShellConfig  StatusBoard  NavigationGate  TaskRunner           │
│   ProcessEnv (宿主机子进程环境隔离)  PlatformServices/ToolServices│
└────────────────────────────────────────────────────────────────┘
```

依赖只能向下。三条硬规则：

1. **`core` 不依赖 Widgets/Gui。** 由 CMake 链接关系保证（`tengwangge_core` 只链接 `Qt5::Core`），
   并由 ctest `core_layering` 扫描 `src/core` 的 `#include` 和链接声明兜底。
2. **`shell` 不认识任何具体工具。** 它只通过 `ITool` 和一个已经填好的 `ToolRegistry` 工作；
   测试里注入假工具即可验证全部外壳行为。
3. **工具之间互不依赖，也不依赖 `MainWindow`。** 工具只看到 `ITool`、`ToolContext` 和
   `ToolServices`。

为什么 core 单独成库：日志、状态、导航锁、数据目录是平台语义，不是界面语义。把它们放在
无 Widgets 的库里，可以用 `QCoreApplication` 直接测，将来也能被命令行工具或后台服务复用。

## 2. 工具接口（`src/shell/i_tool.h`）

```cpp
class ITool {
public:
    virtual ToolInfo info() const = 0;                          // id/标题/摘要/图标键/排序
    virtual bool initialize(const ToolContext&, QString *err) = 0;
    virtual QVector<ToolPage> createPages() = 0;
    virtual void activated() {}
    virtual void pageActivated(const QString &pageId) { (void)pageId; }
    virtual void deactivated() {}
    virtual void themeChanged() {}
    virtual QString aiContextSummary() const { return {}; }
    virtual bool handleIntent(const ToolIntent &intent) { (void)intent; return false; }
    virtual void shutdown() {}
};
```

| 阶段 | 何时调用 | 约定 |
| --- | --- | --- |
| `info()` | 注册时和之后任意时刻 | 纯数据，不能有副作用；`id` 必须是合法标识（小写字母开头，字母数字，可用 `.`/`-` 分段） |
| `initialize()` | 窗口构造时，对所有工具**急切**调用一次 | 不创建 Widgets；保存 `ToolContext`；返回 `false` 或抛异常 = 该工具“不可用” |
| `createPages()` | 工具**第一次被选中**时调用一次 | 返回的页面所有权移交外壳；页面清单非法（空、重复 id、空指针）= 该工具“不可用” |
| `activated()` | 每次被切换为当前工具 | 重复选择同一工具不会重复通知 |
| `deactivated()` | 切换到别的工具时 | 与 `activated()` 成对 |
| `themeChanged()` | 全局切换深/浅色主题或密度时 | 对已建页的就绪工具广播，用于刷新语法高亮、差异着色、自绘流程图与行号栏等 |
| `aiContextSummary()` | AI 副驾发起诊断/流式问答时 | 返回当前工具脱敏后的实时业务上下文摘要（不超过 ~1500 字，严禁包含密码/密钥/Token） |
| `shutdown()` | 窗口销毁前，每个就绪工具一次 | 停止计时器、自动保存挂起编辑、释放锁；`ToolHost::shutdown()` 幂等 |

要点：

- **失败隔离。** 一个工具初始化或建页失败，只让它在工具栏变灰并标“不可用”，选中它能看到原因；
  其他工具不受影响。失败时平台会兜底释放它持有的导航锁并写一条平台错误日志。
- **页面只建一次。** 切换工具只改变外层栈的当前项，各工具的当前页和控件状态天然保留。
- **标识会进入目录名和对象名**，所以限制字符集，不允许路径分隔符和大小写差异。

## 3. 外壳服务（`src/core/platform_services.h`）

`PlatformServices` 拥有三个共享对象，`ToolServices` 是发给每个工具的小句柄（可复制，自动带上
工具 id）：

| 能力 | API | 说明 |
| --- | --- | --- |
| 日志 | `logInfo/Success/Warning/Error(msg)` | 写入同一个 `LogBuffer` 环形缓冲，每条带来源工具 id；日志面板默认只显示当前工具 + 平台条目 |
| 状态栏 | `showStatus(state, text, timeoutMs)` / `clearStatus()` | 每个工具各一条；状态是显式枚举（`Idle/Info/Busy/Success/Error`），不靠文字猜；信息/成功默认 6 秒后回到“就绪”，进行中/错误保持到被替换或清除 |
| 运行态锁 | `lockNavigation(reason)` → `NavigationLock` | 长任务期间持有；ref-counted，多把锁可并存；按工具维度生效（仅保护运行中工具自身页内切换与关闭标签，并在左侧栏/标签显示琥珀色运行态徽章，不冻结其他空闲工具）；窗口退出时触发确认保护 |
| 跨工具跳转 | `requestNavigation(toolId, pageId)` | 由外壳统一切换至目标工具及指定子页面 |
| 跨工具 Intent 总线 | `dispatchIntent(targetToolId, action, payload, openInSplit)` | 在不引入工具间头文件耦合的前提下投递结构化数据，支持一键在右侧分屏打开目标工具并载入内容 |
| 数据目录 | `dataDir(&err)` | `<根>/tools/<工具id>/`，每个工具只拿到自己的目录 |

**为什么导航锁不是 `setNavigationEnabled(bool)`：** 两个任务互相覆盖、或某个任务忘了恢复，
布尔开关就会错乱。带原因的引用计数锁没有这个问题，状态栏还能说明“为什么不能切换”。
工具被关闭或初始化失败时，平台调用 `releaseAllFor(toolId)` 兜底。

`ToolServices` 内部用 `QPointer` 指向平台：平台销毁后所有调用退化为空操作，不会崩溃。

## 4. 两层导航、分屏对照与双引擎 AI 运维副驾

```
┌ 2px 极光能量顶带（#auroraTopStrip）                                                       ┐
├ 顶部 44px 精简工作区栏（#topBar）                                                          ┤
│ [☰] │ [已打开工具 Tab 1 ×][Tab 2 ×][»] [速搜 Ctrl+K][✦ AI 副驾][分屏][浅色][日志][帮助][退出]│
├──────────────┬─────────────────────────────────────────────────────┬──────────────────────┤
│ 左侧可折叠栏  │ [页面1] [页面2]  ← ToolView 页面条（单页自动隐藏）   │ ✦ AI 运维副驾 (Ctrl+J)│
│ (#sidebar    ├──────────────────────────┬──────────────────────────┤ [离线专家 / 在线SSE]  │
│  188px/52px) │ 主工具工作区（或工具中心）│ 右侧分屏对照窗格 (Ctrl+\) │ MD4C GFM 富文本对话流 │
│ [全部|常用|最近]│ AI 态势中枢 / 业务工具   │ 任意第二工具并排协同     │ [⚡ 一键写入自定义脚本]│
│ ▎🔷 概览  ★  ├──────────────────────────┴──────────────────────────┤ [输入运维意图/脚本...] │
│  🚀 平台部署 ★│ [INFO][…] 平台启动完成 …   ← 底部消息日志框 (Ctrl+L) │ [发送] / [■ 停止]    │
├──────────────┴─────────────────────────────────────────────────────┴──────────────────────┤
│ ● 就绪  用户:nusp 启动时间:… 有效时长:00:05:12            [运行态锁徽章]        [消息日志] ┘
```

- **第一层：左侧可折叠垂直导航栏（`ToolRail`）+ 顶部 `44px` 多标签工作区栏（`openToolTabs`）+ `Ctrl+K` 全局命令面板**。展开态（`188px`）支持「全部 / 常用 / 最近」三态筛选、完整中文名展示与右键置顶，折叠态（`52px`，`Ctrl+B`）切换为极窄图标栏；顶部多标签支持同时打开多个工具一键秒切；`Ctrl+K` 支持拼音首字母检索工具与执行全局动作（唤起 AI 副驾、切换主题、开启分屏、紧凑密度等）。
- **第二层：`ToolView`。** 页面条（`QTabBar`）+ 该工具的页面栈。单页面工具自动隐藏页面条；多页面工具保留各自独立的当前页记忆。
- **右侧双引擎 AI 运维副驾（`AiCopilotPanel`，`Ctrl+J`）**：位于可拖拽水平分割器右侧（小屏三栏同开时自动折叠左侧栏保障视野）。内置零配置**离线麒麟专家引擎**（读取实时主机遥测与 `LogBuffer` 输出结构化 GFM 表格与脚本）与**在线 OpenAI 兼容 SSE 流式引擎**（基于 `Qt5::Network` 接入 Ollama / DeepSeek / Qwen，带无数据超时守卫、手动停止与离线自动降级），并可通过 `Intent` 总线将生成的脚本一键写入「自定义脚本」高亮编辑器。
- **`ToolHost`** 管生命周期和视图创建，不认识 `MainWindow`，可以单独用假工具测试。
- **`MainWindow`** 把 `ToolHost`、运行态锁、状态板、日志缓冲与左右双栏分屏工作区（`Ctrl+\`）粘在一起：切换工具时刷新窗口标题（`滕王阁@<主机名> — <工具> · <页面>`）、多标签条、最近使用列表、日志过滤与状态栏；某个工具持有运行态锁时，仅禁用该工具自身页面条并禁止关闭其标签，同时在左侧栏与顶部标签渲染琥珀色运行中徽章（`●`）并在状态栏提示原因，用户仍可自由切换至其他空闲工具或开启分屏对照。

### 销毁顺序

`MainWindow` 拥有 `PlatformServices` 和 `ToolRegistry`，保证：
工具 `shutdown()` → 所有页面销毁 → 工具对象销毁 → 平台服务销毁。页面或工具里还持有的
`NavigationLock` 在析构时释放，此时平台仍然存活。测试 `lock_destroyingWindowWithLockedToolIsSafe`
覆盖这一点。

## 5. 主题与图标（`Theme` + `resources/theme.qss` + 零依赖 SVG 引擎）

- **次世代双主题 + 双密度**：默认启用 **「Obsidian Aurora AI 深空极光暗色（`#0b0f19` 画布 + `#38bdf8` 霓虹天青 + `#a855f7` 极光紫）」**，支持一键实时切换至 **「Frosted Daylight AI 极昼科技浅色（`#f8fafc` + `#4f46e5` 电光靛蓝）」** 及「标准 / 紧凑」密度；切换时同步更新全局 `QPalette`、`theme.qss` Token、顶栏/页签矢量图标、`LogPanel` 富文本着色、`QSourceHighliter` 双套语法配色（`AiCyberDark` / `AiDaylight`）以及各就绪工具的 `ITool::themeChanged()` 回调，并持久化至 `shell.ini`。
- **零依赖 SVG 矢量图标引擎**：`IconFactory` 基于 `Qt5::Core` 内置 `QXmlStreamReader` 直接渲染 `src/shell/resources/icons/*.svg`，支持双色/多语义动态着色与高分屏缓存，新增工具只需放入 `.svg` 资源即可。
- 所有颜色和字体集中在 `Theme` 结构体。QSS 里用两个 `@` 夹住名字的占位符，加载时展开，
  所以 QSS 和 C++ 绘制代码读的是同一份数值。
- 左侧可折叠导航栏单元由自定义 delegate 绘制（`18×18` 语义着色矢量图标、展开态中文标题 + 置顶星标 / 折叠态极窄图标、青紫渐变光晕选中胶囊、左侧 `3px` 霓虹指示条、焦点虚线框与“不可用”红标），因为 QSS 无法表达这些组合状态。
- 图标由 `IconFactory` 基于内置 SVG 矢量资源与 `QPainter` 现画（覆盖模块图标与 `16×16` 按钮语义小图标），没有外部商业位图素材；**严禁在界面文本中使用彩色位图 Emoji**（防止麒麟 ARM64 FreeType `render glyph failed err=13` 告警）。
- **平台部署引擎模块化分层（`src/tools/deploy/`）**：拆分为 `deploy_shell_fs.cpp`（提权执行、安全归档与属性拷贝）、`deploy_sql_ops.cpp`（达梦/金仓/SQLite/自定义 CLI 数据库执行）、`deploy_config_ops.cpp`（INI/KV/Hosts/XML/批量模板配置改写）、`deploy_plan_io.cpp`（方案 JSON/总表 CSV 与树展平）、`deploy_verify.cpp`（预检、覆盖推演 MD5 与跨文件一致性校验）与 `deploy_engine.cpp`（`executeStep`/`rollbackStep` 编排）6 个高内聚单元，内部跨文件接口收口于 `deploy_engine_internal.h`。
- 工具页面不需要私有样式：通过 `src/shell/page_chrome.h`（`ui::makeSplitter`、`ui::makeActionButton`、`ui::configureDataTable`）和 `role` 属性即可构建统一外观（见 `docs/ADDING_A_TOOL.md`）。
- 资源放在静态库里，链接器可能丢掉未引用的 qrc 目标文件，所以 `Theme::styleSheet()` 显式
  `Q_INIT_RESOURCE`。测试 `theme_stylesheetIsFullyExpanded` 守住这一点。

## 6. 键盘与选中态

| 键 | 作用 |
| --- | --- |
| `Ctrl+0` | 打开「工具中心」分类卡片网格页 |
| `Ctrl+B` | 展开 / 折叠左侧工具导航栏（`188px ↔ 52px` 平滑动画） |
| `Ctrl+J` | 展开 / 收起右侧双引擎 AI 智能运维副驾侧边栏（支持拖拽调宽） |
| `Ctrl+\` | 开启 / 关闭左右双栏分屏对照工作区 |
| `Ctrl+Shift+T` | 实时切换 Obsidian Aurora 极光暗色 / Frosted Daylight 极昼浅色主题 |
| `Ctrl+K` | 打开 Raycast 风格悬浮命令面板，快速检索并跳转工具或执行全局命令 |
| `Ctrl+1 … Ctrl+9` | 切换到第 N 个工具（悬停提示显示快捷键） |
| `Alt+↑ / Alt+↓`（及模块栏内 `←/→/↑/↓`） | 上一个 / 下一个工具，到头不循环 |
| `Ctrl+PageUp / PageDown` | 当前工具的上一页 / 下一页 |
| `F6` | 在 侧边栏 → 页面条 → 主工具页面 → 分屏窗格（可见时） → AI 副驾（可见时） → 消息日志 → 日志开关 间循环焦点 |
| `Ctrl+L` | 展开 / 收起底部常驻消息日志面板（日志框内右键可开启检索/级别筛选条或导出） |
| `F1` | 键盘帮助 |

选中态和焦点态是两个独立的视觉信号，可以同时出现：

- 当前工具：左侧导航栏青紫渐变光晕胶囊 + 左侧 `3px` 霓虹光条与加粗高亮标题；焦点在导航栏时叠加虚线焦点框；不可用工具置灰并标“不可用”，不伪装成激活态。
- 当前页面：紧凑二层页签条高亮底框 + 主题色顶边与粗体文字；页面条获得焦点时底边呈高对比度强调线。
- 后台任务运行中：对应工具的左侧栏项与顶部标签显示琥珀色运行态徽章（`●`）且其自身页面条置灰保护，其他工具与分屏工作区保持完全可用。

这些全部由外壳实现，工具加得再多也不需要每个工具重复处理。

> 说明：页面条焦点用 `tabFocus` 属性而不是 `:focus::tab:selected`，因为后者在 Qt 5.15 的
> QSS 里会错误命中未选中的页签。

## 7. 数据与安全边界

- 数据根目录：`$TENGWANGGE_DATA_DIR`，否则 `~/.local/share/TengWangge`（Qt 的
  `GenericDataLocation` + 产品目录名）。目录名只在 `AppInfo::dataDirName()` 定义一次。
- 根目录拒绝为空、`/`、精确 `/root` 或 `/bin /boot /dev /etc /lib /lib32 /lib64 /proc /sbin /sys /usr` 及其子目录（放行 `/root/.local/share/TengWangge` 以支持麒麟 `root` 管理员直启）；启动时检查，失败则报错退出，不会回退到别处。
- 新建的根目录权限为 `0700`；`shell.ini`（含分屏与 AI 副驾展开状态）、`scripts.json`、`history.json`、`ai_copilot.ini` 与滚动日志均为 `0600` 属主读写权限。
- 宿主机子进程环境隔离：`TengWangge.sh` 在覆盖 `LD_LIBRARY_PATH` 前备份 `TW_ORIG_LD_LIBRARY_PATH` 等原始环境变量；所有工具拉起外部系统工具（`gdb`/`tar`/`unzip`/`python3`/`disql` 等）均通过 `tw::cleanHostProcessEnvironment()` 恢复宿主机环境，避免便携包 Qt5 运行库污染子进程。
- AI 副驾仅将非敏感的引擎模式、API 地址与模型名称写入 `ai_copilot.ini`；**API Key 仅驻留内存会话或读取环境变量 `TENGWANGGE_AI_API_KEY`，绝不落盘到配置或日志**；`MarkdownRenderer` 强制开启 `MD_FLAG_NOHTML` 阻断原始 HTML 注入；所有 7 大业务/诊断工具的 `aiContextSummary()` 均自动脱敏密码/密钥/Token 字段。
- 平台部署提权与归档安全：`runShellAsUser()` 使用认证哨兵彻底阻断 `su` 命令失败后回退 `sudo` 二次执行；自定义 DB CLI 通过 `$DB_PASSWORD` 环境变量透传密码并对输出脱敏（不出现在 `/bin/sh -c` 参数中）；`.tar` 与 `.zip` 解压前均执行对称符号链接 Zip-Slip 越界逃逸校验。
- 自定义脚本子进程置于独立 Unix 进程组（`setpgid`），停止或超时按进程组整树回收，且单次流式捕获设有 `512 KB` / `4000` 行上限防止异常脚本拖垮 GUI。
- 平台不读取、不写入任何其他产品（包括 platformToolNew）的路径；源码里没有密钥、令牌或
  部署凭据，也没有任何绝对路径依赖。

## 8. 为什么暂时不做插件 ABI

插件 ABI 一旦发布就要长期兼容。当前 `ITool` 虽然很小，但生命周期细节（失败语义、锁的兜底、
页面所有权）还要被第一个真实业务工具验证。编译期接入的工具已经与外壳完全解耦（独立静态库，
只依赖 `ITool`/`ToolServices`），将来改成动态加载只需要：给 `ITool` 加一个 C 风格的入口、
明确 ABI 版本号，并保证 `ToolServices` 跨库边界可用。工具代码本身不用改。

## 9. 测试策略

| 测试 | 内容 |
| --- | --- |
| `core_tests` | 只链接 Qt Core + Qt Test，用 `QCoreApplication`：标识校验、数据目录隔离与系统目录拒绝、日志环形缓冲、状态超时与代际、导航锁引用计数、`ToolServices` 在平台销毁后的行为 |
| `core_layering` | 扫描 `src/core`，不允许出现 Widgets/Gui 的 include 或链接 |
| `ui_tests` | offscreen：注册表排序与校验；`ToolHost` 的惰性建页、生命周期配对、失败隔离；两层导航；导航锁（含键盘、焦点恢复、关闭确认、销毁安全）；状态与日志；全部键盘快捷键；主题展开；内置工具 |

`ui_tests` 里的工具大多是 `FakeTool`，所以这些测试不依赖任何具体业务工具。设置
`TENGWANGGE_SCREENSHOT_DIR` 会在关键状态保存截图。
