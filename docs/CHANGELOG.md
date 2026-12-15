# 变更记录（Changelog）

本文件记录滕王阁（TengWangge）每一批代码改动、修改前备份位置、麒麟实机验证结果与对应 Git 提交，便于追溯与回滚。

---

## 2026-12-09 · 分支 `feat/ai-nextgen-ui`（`v2.0.0` AI 次世代科技感 UI + 外部开源生态融合）

**主题**：在独立分支 `feat/ai-nextgen-ui` 上解除传统纯内部依赖束缚，融合三大 MIT 开源引擎与官方 `Qt5::Network` / `Qt5::Svg` 模块，打造面向 AI 时代的深空极光态势中枢与双引擎智能运维副驾

### 主要改动
1. **引入三大外部开源组件（`third_party/`，MIT 协议）与 `Qt5::Network` / `Qt5::Svg`**
   - **`MD4C`**（`third_party/md4c`）：CommonMark + GFM 高速 C99 Markdown 解析器，驱动 AI 副驾结构化表格、代码块与引用块渲染；
   - **`QSourceHighliter`**（`third_party/qsourcehighliter`）：零正则多语言高速语法高亮引擎，新增 `AiCyberDark` / `AiDaylight` 双套 AI 霓虹配色并接入「自定义脚本」代码编辑器（自动按 Bash / Python3 切换语法高亮）；
   - **`QtWaitingSpinner`**（`third_party/qtwaitingspinner`）：平滑旋转矢量微加载器，驱动 AI 推理状态动效。
2. **次世代深空极光 / 极昼科技双主题与发光导航外壳**（`src/shell/theme.cpp`、`src/shell/resources/theme.qss`、`src/shell/tool_rail.cpp`）
   - 默认启用 **Obsidian Aurora AI（深空黑曜石 `#0b0f19` + 霓虹天青 `#38bdf8` + 极光紫 `#a855f7`）**，一键切换 **Frosted Daylight AI（极昼冷白科技风）**；
   - 窗口顶边新增 `2px` 极光渐变能量灯带，主按钮与进度条升级为蓝-靛-紫三色线性渐变，左侧栏选中项升级为水平渐变光晕胶囊 + 左侧发光霓虹指示条。
3. **AI 智能运维态势中枢首页（Bento Mission Control）**（`src/tools/welcome/welcome_tool.cpp`）
   - 顶部 **`AuroraHeroBanner`**：自定义 `QPainter` 渲染点阵科技网格与动态双正弦极光能量波，内嵌自然语言 AI 指令输入栏与 4 枚快捷意图胶囊；
   - 中部三联 **`SparklineBentoCard`**：实时采样 CPU / 物理内存 / 根分区并绘制 36 点平滑发光面积波形图与呼吸端点；
   - 底部 3×3 **`BentoModuleCard`** 发光玻璃模块矩阵，单击直达任意模块。
4. **双引擎 AI 智能运维副驾侧边栏（`Ctrl+J` / 顶栏 `✦ AI 副驾`）**（`src/shell/ai_copilot_panel.{h,cpp}`）
   - **内置离线麒麟专家引擎**（内网零配置即用，结合本机实时指标与平台日志流式生成排障表格与可执行 Bash/Python 脚本）+ **在线 OpenAI 兼容流式引擎**（支持接入本地 Ollama / DeepSeek / Qwen SSE 流式接口，带无数据超时守卫、手动「■ 停止」中断与离线自动无感回退）；
   - **跨工具闭环联动与安全加固**：AI 生成脚本后支持多代码块可执行脚本优先识别与 **「⚡ 一键写入自定义脚本」**；`MD4C` 强制开启 `MD_FLAG_NOHTML` 阻断原始 HTML 注入；引擎配置以 `0600` 权限持久化至 `ai_copilot.ini`（`API Key` 仅驻留内存或读取 `TENGWANGGE_AI_API_KEY`，绝不落盘）。
5. **全链路健壮性、主题实时切换与小屏布局加固**
   - 扩展 `ITool::themeChanged()`、`ToolHost::notifyThemeChanged()`、`LogPanel::refreshTheme()` 与顶栏/页签矢量图标重绘，消除深/浅色实时切换时的残留旧色；
   - 「自定义脚本」支持 Unix 独立进程组（`setpgid`）整树终止回收、`512 KB` / `4000` 行超量输出防卡死限流、流式 `QTextDecoder` 防分包乱码、长标题省略防裁切、编辑器行号栏、JSON 清单批量导入、自定义环境变量与报错一键「✦ AI 诊断」闭环；
   - AI 副驾接入可拖拽水平分割器，窄屏下与双栏分屏同开时自动折叠左侧栏并纳入 `F6` 焦点环；升级历史消息 HTML 增量缓存 + `65ms` 流式节流 + 智能滚动保持 + 滑动上下文窗口 + `ITool::aiContextSummary()` 实时业务上下文感知；
   - 放行 `/root/.local/share/TengWangge` 解决麒麟 `root` 管理员启动拒载；新增 `cleanHostProcessEnvironment()` 并在 `TengWangge.sh` 中保存宿主机原始环境，杜绝便携包 `LD_LIBRARY_PATH` 污染外部 `gdb`/`tar`/`python3`/`disql` 子进程；全量移除界面彩色 Emoji（改用平台 SVG 矢量图标）消除麒麟 ARM64 `render glyph failed err=13` 警告；
   - 极光首页改用真实 `/proc` 遥测起绘曲线，远程 SSH/X11 自动静态极光降耗，补齐 10 大模块配置清单与 12 项快捷键表并将 Bento 3×3 末位升级为「AI 运维副驾」直达入口；
   - 平台部署批量配置模板 `mode=replace_keys` 支持 `section=<节名>`（及模板自带静态 `[Section]` 头）按节作用域替换；补齐 `scripts/build_x86_64_bundle.sh` 统一打包脚本、`THIRD_PARTY_NOTICES.md` 与 `packaging/github-actions-ci.yml`；
   - **暗色主题全模块视觉修复与瘦身加固**：修复文件对比（行/字符差异高亮、三方合并冲突块、填充斜线）、平台部署（流程图节点/分组底色、配置 Diff 预览）及 `theme.qss` 中 `statSame`/`statDiff` 徽章在暗黑模式下的浅色残留并全量接入 `ITool::themeChanged()`；双架构打包脚本切换 Qt5 插件白名单，剔除冗余 `VirtualKeyboard`/`Wayland`/`QML`/`Quick`/`KF5` 依赖（`x86_64` 全量包由 `46 MB` 瘦身至 `38 MB`，`ARM64` 包瘦身至 `37 MB`），同时补齐 `TengWangge.sh` 对系统 `libQt5NetworkKS.so.5` 与 `ldd` 的防闪退校验；
   - **防丢编辑、状态持久、安全与全工具 AI 上下文闭环**：自定义脚本切换列表项与窗口关闭自动保存未点保存的修改，持久化最近 30 条执行历史至 `history.json`（`0600`）；`ShellConfig` 新增分屏工具与 AI 副驾展开状态持久化；修复平台部署自定义 DB CLI 命令行模板明文密码暴露（改为环境变量 `"$DB_PASSWORD"` 展开 + 输出脱敏）并补齐 `.zip` 压缩包 `unzip -Z` / `unzip -p` 软链逃逸对称校验；为平台部署、崩溃分析、参数检查、文件对比与筛选去重补齐脱敏实时 `ITool::aiContextSummary()`（至此 7/7 核心业务与诊断工具 100% 接入），并为参数检查接入 `themeChanged()` 实时重绘行号栏与高亮；
   - **架构模块化重构与全文档对齐**：将 `6,922` 行 `deploy_engine.cpp` 无损拆分为 6 个高内聚子模块（`deploy_shell_fs` / `deploy_sql_ops` / `deploy_config_ops` / `deploy_plan_io` / `deploy_verify` / `deploy_engine` + `deploy_engine_internal.h`），提升增量并发编译效率与职责隔离度；同步更新全部 5 份项目文档至 `v2.0.0` 最新实态。

### `v2.0.0`（`feat/ai-nextgen-ui`）双架构免源码部署包（全量 6/6 CTest + `fcitx-qt5` + SHA-256 校验通过）
- `TengWangge-2.0.0-kylin-x86_64.tar.gz`（`38 MB`，SHA-256: `fba00994da9626ac05afa782a75d8a129e6fe7a7d4d15b58a5d3513b2a505c4b`）
- `TengWangge-2.0.0-kylin-x86_64-lite.tar.gz`（`1.3 MB`，SHA-256: `767ad089c47a872116c17b6898ec2954cac02c15a2eae37f51b47c71aac66302`）
- `TengWangge-2.0.0-kylin-aarch64.tar.gz`（`37 MB`，SHA-256: `e2b88572d2ad325a8c78dfdead5eef96eb8411a2796cfed2523eb71074443dca`）

---

## 2026-12-09 · 正式发布稳定版 `tengwangge_v1.1.2`（`v1.1.2` 全文档同步与版本冻结）

**主题**：将包含 Wave 1 & Wave 2 视觉/架构突破、安全加固与「自定义脚本」扩展模块的稳定基线正式定版为 `v1.1.2`（Git Tag `tengwangge_v1.1.2`），并同步更新全套 5 份项目文档

### 主要改动
1. **版本号统一升级至 `1.1.2`**：同步更新 `CMakeLists.txt`、`scripts/build_arm64_bundle.sh`、`packaging/tengwangge.spec`、`packaging/build_rpm.sh`；
2. **全量文档对齐 `v1.1.2`**：同步更新 `README.md`、`docs/ARCHITECTURE.md`、`docs/ADDING_A_TOOL.md`、`docs/DEPLOYMENT.md`、`docs/CHANGELOG.md`（覆盖 10 大内置模块、Raycast 悬浮命令面板、语义状态胶囊、270° 环形硬件仪表盘、左右双栏分屏、单工具运行态徽章、跨工具 Intent 总线与提权/软链安全加固）。

### `v1.1.2` 正式版双架构免源码部署包（全量 6/6 CTest + `fcitx-qt5` + SHA-256 校验通过）
- `TengWangge-1.1.2-kylin-x86_64.tar.gz`（SHA-256: `78ef61f50bf545a6b02868f22e3edd7a73bdec61d711ae788918cc6bf0e45c8c`）
- `TengWangge-1.1.2-kylin-x86_64-lite.tar.gz`（SHA-256: `d9cef31934f35d4a70101e14fde46f3fcf0704378273deace9522ee561f01b90`）
- `TengWangge-1.1.2-kylin-aarch64.tar.gz`（SHA-256: `b62f4bb3f39957d5928e288f7c2d86af72dca40413622893c468499d9b5f61fc`）

---

## 2026-12-09 · 新增「自定义脚本」扩展功能工具（手动新增脚本功能 + 异步实时执行过程与结果返回）

**主题**：支持用户无需重新编译即可在界面中手动新增、管理、保存与执行任意 Shell / Python 自定义脚本功能，实时流式查看执行过程与最终结果

### 主要改动
1. **新增内置工具 `custom-scripts`（「自定义脚本」）**（`src/tools/custom_scripts/`、`src/shell/resources/icons/script.svg`、`src/tools/builtin_tools.cpp`）
   - **左侧功能管理区**：支持 `+ 新建`、本地 `.sh`/`.py` 脚本一键导入、搜索与分类过滤、复制/删除/导出清单，并内置「示例」&「回退」（含 3 个运维/巡检/Python 示例脚本）；所有自定义功能自动原子持久化至隔离目录 `scripts.json`（`0600` 权限）。
   - **右侧脚本配置与异步执行区**：支持 `Bash` / `Shell` / `Python 3` / `直接执行文件` 四种模式、内联代码编辑与外部脚本路径切换、运行参数解析（支持引号参数）、工作目录与超时控制；
   - **实时过程与结果返回**：基于 `QProcess` 异步流式捕获标准输出与错误输出（错误行自动标红）、实时耗时计时、退出码与状态展示、按通道筛选/复制/导出日志、随时停止进程；内置最近 30 条「执行历史」表（带语义状态胶囊）及一键「分屏对比输出」（通过 Intent 总线与上次输出在右侧「文件对比」中并排对照）。
2. **单元测试与麒麟实机视觉核查**（`tests/ui_tests.cpp`）
   - 新增 `customScripts_addPersistExecuteAndSample` 验证新增、带参执行（stdout/stderr/退出码）、失败码捕获、示例加载与回退、`scripts.json` 持久化，6/6 CTest 全部通过，浅色/深色实机截屏核查通过。

### 双架构免源码部署包（全量 6/6 CTest + `fcitx-qt5` + SHA-256 校验通过）
- `TengWangge-1.1.1-kylin-x86_64.tar.gz`（SHA-256: `44f0ced1d52732714d509dd0e66ecfd24c5e655a6ae5a494bed859a9b1c77df1`）
- `TengWangge-1.1.1-kylin-x86_64-lite.tar.gz`（SHA-256: `b268f1c1b24c7f3ab87d1b4b982392638fa57569bfb8e8b35f62c54cef89fee8`）
- `TengWangge-1.1.1-kylin-aarch64.tar.gz`（SHA-256: `806c5df5bfa647ce3301c37e8e9bb6f4f895a2f14845318a7eded72559a0ba8c`）

---

## 2026-12-08 · 安全加固与缺陷修复（提权防二次执行 + 软链逃逸拦截 + 步骤详情刷新 + 文档对齐）

**主题**：针对第三方代码审计逐条核查源码，落地高危与高价值修复，剔除过度限制

### 主要改动
1. **彻底消除 `su` 失败后误回退 `sudo` 二次执行的高危缺陷**（`src/tools/deploy/deploy_engine.cpp`）
   - 在 `runShellAsUser()` 中向 `su` 命令前置不可伪造的认证哨兵（`__TW_SU_AUTH_OK_9F3A__`）；
   - 只要输出中出现哨兵即确认 `su` 已通过认证并启动命令，即使命令本身返回非 0 退出码也**绝不再回退 `sudo` 二次执行** `mv`/`rm`/SQL；同时对报错回显中的密码字段做脱敏替换（`***`）。
2. **提权环境变量名白名单与 `tar` 符号链接逃逸拦截**（`src/tools/deploy/deploy_engine.cpp`）
   - 新增 `isSafeShellIdentifier()` 校验，仅允许合法 Shell 变量名（`^[A-Za-z_][A-Za-z0-9_]*$`）拼入 `export`；
   - `listArchiveEntries()` 对 `.tar` 包增加 `tar -tvf` 符号链接目标校验：放行包内合法相对软链（如 `liba.so -> liba.so.1`），拦截指向绝对路径或通过 `../` 逃逸解压根目录的恶意软链。
3. **崩溃分析步骤详情首行刷新与主/危险按钮高对比度焦点环**（`src/tools/core_analyze_high/high_tool.cpp`、`src/shell/resources/theme.qss`）
   - `HighAnalyzePage::showSteps()` 在 `setCurrentCell(0, 0)` 后显式调用 `focusStep(0)`，修复原本已在第 0 行时详情框停留在「尚未执行」的缺陷；
   - 为 `QPushButton[role="primary"]:focus` 与 `QPushButton[role="danger"]:focus` 增加 `2px` 高对比度焦点边框。
4. **文档同步与回归测试**（`docs/ARCHITECTURE.md`、`tests/ui_tests.cpp`）
   - 同步更新 `docs/ARCHITECTURE.md` 中的 Wave 2 单工具运行态徽章、左右分屏与 Intent 总线说明；
   - 新增 `deploy_tarSymlinkEscapeRejectedAndRelativeAllowed` 与步骤详情非「尚未执行」回归断言，6/6 CTest 全部通过。

### 双架构免源码部署包（全量 6/6 CTest + `fcitx-qt5` + SHA-256 校验通过）
- `TengWangge-1.1.1-kylin-x86_64.tar.gz`（SHA-256: `89b320a863357d158cd82cb055e10d8c93063df9baaf89fb759e9983c6d2a8b8`）
- `TengWangge-1.1.1-kylin-x86_64-lite.tar.gz`（SHA-256: `6fa4052bc1dbaa21c22da28622f1417f24a058bbfdae6cc828484234ebc480aa`）
- `TengWangge-1.1.1-kylin-aarch64.tar.gz`（SHA-256: `0ec4c240c5434c689609d2e29e8da208eed3a67f002d467af84a1a2083c0ee90`）

---

## 2026-12-07 · 多任务与架构松绑（Wave 2：左右双栏分屏工作区 + 单工具运行态徽章 + 跨工具 Intent 总线）

**主题**：解除全局导航锁定限制，支持任意双工具并排分屏对照与跨模块结构化数据一键投递

### 主要改动
1. **左右双栏分屏工作区**（`src/shell/main_window.{h,cpp}`、`src/shell/tool_host.{h,cpp}`、`src/shell/resources/theme.qss`）
   - 新增可拖拽水平双栏工作区，支持顶部「分屏」按钮、`Ctrl+\`、`Ctrl+K` 命令面板及左侧栏/标签右键「◫ 在右侧分屏打开」；
   - 右侧分屏顶栏内置工具下拉切换、一键左右互换（`⇄`）与关闭按钮（`×`），浅色/深色主题全适配。
2. **解除全局导航锁 → 单工具异步运行态徽章**（`src/core/navigation_gate.{h,cpp}`、`src/shell/tool_rail.{h,cpp}`、`src/shell/main_window.cpp`）
   - `NavigationGate` 新增 `isToolBusy()`、`toolBusyReason()`、`busyToolIds()`；
   - 后台任务执行期间不再冻结侧边栏、多标签条、`Ctrl+K` 与其他空闲工具，仅保护运行中工具自身的页内切换并禁止关闭其标签，同时在左侧栏与顶部标签渲染琥珀色运行中徽章（`●`）。
3. **跨工具 Intent 总线（`PlatformServices::dispatchIntent`）**（`src/core/platform_services.{h,cpp}`、`src/shell/i_tool.h`、`src/tools/compare/compare_tool.{h,cpp}`、`src/tools/core_analyze_high/high_tool.{h,cpp}`）
   - 新增结构化 `ToolIntent` 总线与 `ITool::handleIntent()`，支持指定 `openInSplit = true` 直接在右侧分屏打开目标工具并载入数据；
   - **文件对比**已接入 `compare.texts` / `compare.files` / `compare.ini` 意图处理；**崩溃分析**工具栏新增「分屏对比」按钮，一键将崩溃分析报告投递至右侧分屏对比。
4. **单元测试**（`tests/core_tests.cpp`、`tests/ui_tests.cpp`）
   - 新增 `navigationGatePerToolBusyAndIntentBus` 与 `wave2_splitViewAndIntentBus`，同步更新单工具非阻塞锁测试，6/6 CTest 全部通过。

### 双架构免源码部署包（全量 6/6 CTest + `fcitx-qt5` + SHA-256 校验通过）
- `TengWangge-1.1.1-kylin-x86_64.tar.gz`（SHA-256: `90be2e0040cb4d1c59864780c64ebda47cfd70e52b8c9c3df3aeaae35abe60da`）
- `TengWangge-1.1.1-kylin-x86_64-lite.tar.gz`（SHA-256: `eb561d2452738fa89b19ba6c48f29a3d2a6eadcb74bd93ddc50239ef85383b47`）
- `TengWangge-1.1.1-kylin-aarch64.tar.gz`（SHA-256: `062532c16f6659a09315ab0440b34776dc5ec945fff2b98fb4a2ba90183dcfa8`）

---

## 2026-12-07 · 旗舰级 UI 突破（Wave 1：Raycast 悬浮命令面板 + 语义状态胶囊 + 侧栏微动效 + 实时硬件环形仪表盘）

**主题**：打破传统静态表单观感，在纯 Qt 5.15 零外部依赖前提下引入自定义富样式绘制、微动效与实时可视化仪表盘

### 主要改动
1. **Raycast 级无边框悬浮命令面板（`Ctrl+K`）**（`src/shell/quick_launcher.{h,cpp}`、`src/shell/resources/theme.qss`）
   - 无边框圆角悬浮窗居中弹出，内置 48px 大搜索头、`ESC` 键帽与底部实时计数；
   - 自定义双行富样式 `CommandPaletteDelegate`：左侧 32×32 图标卡片、粗体标题 + 分类胶囊徽章、副标题简介与右侧快捷键帽（`Ctrl+1..9`、`Ctrl+Shift+T`、`Ctrl+B` 等）。
2. **Linear / GitHub 风格「语义状态胶囊 Delegate」**（`src/shell/page_chrome.{h,cpp}`）
   - 新增 `ui::makeStatusPillDelegate()`，自动将表格中「匹配 / 不匹配 / 成功 / 失败 / SIGSEGV / 符号匹配完整」等状态渲染为带圆点的圆角语义胶囊，已接入 **筛选去重** 与 **崩溃分析** 结果表，自动适配深浅主题。
3. **侧栏丝滑过渡动画**（`src/shell/main_window.cpp`）
   - 左侧导航栏展开/折叠切换改为 `150ms OutCubic` 平滑 `QVariantAnimation`。
4. **本机信息实时硬件环形仪表盘**（`src/tools/sysinfo/sysinfo_tool.cpp`）
   - 纯 `QPainter` 实现 270° 抗锯齿圆弧仪表盘（CPU 负载 / 物理内存 / 根分区磁盘），每 2 秒实时采样 `/proc/stat`、`/proc/meminfo` 与 `QStorageInfo`，零外部依赖，麒麟实机浅色/深色截屏核验通过。

### 双架构免源码部署包（全量 6/6 CTest + `fcitx-qt5` + SHA-256 校验通过）
- `TengWangge-1.1.1-kylin-x86_64.tar.gz`（SHA-256: `a6760158d30a134cde7d17efb00dfaf004d52fb0b96f0fb439b6520191eaec38`）
- `TengWangge-1.1.1-kylin-x86_64-lite.tar.gz`（SHA-256: `131547a0e3ef1c5a7ec430b915538b96223274630642848072b21f6998bf19f2`）
- `TengWangge-1.1.1-kylin-aarch64.tar.gz`（SHA-256: `7c819935fdcbec0499fae45809e507c7fecab4045e369f53e52db715890a1347`）

---

## 2026-12-05 · 批量模板新增「原位替换已有同名键行（空白/TAB/等号）」写入模式

**主题**：支持 1 条规则直接原位整组替换配置文件中的多行同名键（如 `name\ttom` / `name\tjam` / `name\ttim`），无需手写正则，保留前后其他配置行位置不变

### 主要改动
1. **引擎支持 `mode=replace_keys`**（`src/tools/deploy/deploy_engine.cpp`）：自动提取模板每行首列键名（兼容空格、TAB 与 `=` 分隔），清除原文件中全部同名键行，并在首条匹配行原位整组写入新列表（新旧条目数不同亦无残余）；
2. **批量模板表单新增下拉选项**（`src/tools/deploy/config_rules_dialog.cpp`）：在「写入模式」下拉框新增「原位替换已有同名键行（空白/TAB/等号）」；
3. **单元测试**（`tests/ui_tests.cpp`）：新增 `deploy_batchTemplateReplaceSameKeysInPlace`，验证 3 换 3 与 3 换 2 均精准原位替换，双架构 6/6 CTest 全部通过。

### 双架构免源码部署包（全量 6/6 CTest + `fcitx-qt5` + SHA-256 校验通过）
- `TengWangge-1.1.1-kylin-x86_64.tar.gz`（SHA-256: `7490a3182f9a8a045357e503b5129525759b2d5f2cda60b3e6cf5c116c838480`）
- `TengWangge-1.1.1-kylin-x86_64-lite.tar.gz`（SHA-256: `4f11a4b6e485ba8a802b88e70054362de22dc0ff47d25864bced7a1d9be122eb`）
- `TengWangge-1.1.1-kylin-aarch64.tar.gz`（SHA-256: `129b8f91474a1a2d8d38f395c57675a740bbc688d1e40386c55f7bd47b5d9130`）

---

## 2026-12-05 · 版本号与标签统一对齐：`tengwangge_v1.1.1`（`v1.1.1` 正式版）

**主题**：将全仓版本号（`CMakeLists.txt`、`build_arm64_bundle.sh`、`tengwangge.spec`、`build_rpm.sh`）、文档、双架构三包产物名与 Git 标签统一对齐至 **`1.1.1`**（`tengwangge_v1.1.1`），涵盖 Phase 1~3 UI/布局/双主题/SVG 图标/命令面板、深色 `QPalette` 修复、三新模块示例/示例回退对齐及文档同步

### `v1.1.1` 双架构免源码正式包（全量 6/6 CTest + `fcitx-qt5` + SHA-256 校验通过）
- `TengWangge-1.1.1-kylin-x86_64.tar.gz`（31 MB，SHA-256: `a64df693c321908f597c7a6d611c9176f86bd9bef48096ed4973d17d0e8b0268`）
- `TengWangge-1.1.1-kylin-x86_64-lite.tar.gz`（1.0 MB，SHA-256: `885e9297fb9d154199131cd8239947762b88ba3e66250aa420cdf58cde76a011`）
- `TengWangge-1.1.1-kylin-aarch64.tar.gz`（38 MB，SHA-256: `49844ea87752b6c03de407b4aad055eeb06285df8fe1b72aaf9f1f4eeca227a1`）

---

## 2026-12-05 · 新并入三模块规范对齐（一键「示例」+「示例回退」+ 麒麟实机浅色/深色数据态截图核查）

**主题**：将 **崩溃分析**、**筛选去重**、**参数检查** 全面对齐全平台「示例 / 示例回退」交互规范，补充自动化单测与麒麟实机数据态截图核验

### 主要改动
1. **崩溃分析**（`src/tools/core_analyze_high/high_tool.{h,cpp}`）：新增 `示例`（加载模拟 `SIGSEGV` 崩溃 4 步分析结论、调用栈与中文建议）与 `示例回退`（无缝恢复原输入与状态）；
2. **筛选去重**（`src/tools/filter_unique_high/high_filter_page.{h,cpp}`）：新增 `示例`（在隔离目录生成含 `logs`/`backup`/`config`/`cache`/`bin` 的 9 文件目录树并自动执行 `.tmp/.bak/debug` 筛选）与 `示例回退`；
3. **参数检查**（`src/tools/param_check_high/check_high_page.{h,cpp}`）：新增 `示例`（加载 17 项多级 JSON 服务/数据库/告警配置并自动展开结构树）与 `示例回退`；
4. **验证与截图核查**（`tests/ui_tests.cpp`）：新增 `threeMergedTools_sampleAndRevertAlignment` 单测并截取麒麟实机浅色/深色数据态核验图，四窗格清晰无重叠无露白，双架构 **6/6 CTest** 100% 通过。

### 双架构免源码部署包（全量 6/6 CTest + `fcitx-qt5` + SHA-256 校验通过）
- `TengWangge-1.1.0-kylin-x86_64.tar.gz`（SHA-256: `69ddc94dc0c7b4796cfccbf94a162d2ffb4f5bed0520c459e744dadbd5028e3c`）
- `TengWangge-1.1.0-kylin-x86_64-lite.tar.gz`（SHA-256: `36d1e3a907cf1c4bed92b6621c89f25ee3ecb2b29ce937f7a9dd3add2a966140`）
- `TengWangge-1.1.0-kylin-aarch64.tar.gz`（SHA-256: `b2d957a6562ae296fdde6e0d45153809a23462c8e05c2af844850a2382146f7e`）

---

## 2026-12-05 · 深色模式全局 `QPalette` 修复与小屏按钮横边距优化

**主题**：修复麒麟实机深色模式下子页面底板透出系统浅色背景、复选框文字不可见以及小屏工具栏偏宽的问题

### 主要改动
1. **全局 `QPalette` 与页面容器全覆盖**（`src/shell/theme.{h,cpp}`、`src/shell/main_window.cpp`、`src/shell/resources/theme.qss`）
   - 为 `Theme` 增加完整 `palette()`，切换主题时同步应用到 `qApp->setPalette()` 与主窗口，确保所有子页面、分割条、弹窗、右键菜单、下拉列表与复选框 100% 统一深色底板，彻底消除露白；
   - 收紧按钮横向内边距（`11px → 8px`），提升 1280/1366 宽屏下工具栏展示余量。

### 双架构免源码部署包（全量 6/6 CTest + `fcitx-qt5` + SHA-256 校验通过）
- `TengWangge-1.1.0-kylin-x86_64.tar.gz`（SHA-256: `8edc79b61b6a5d2457b48bb4f8a27d2df6433f30e2ade5d94718d73885f54bdf`）
- `TengWangge-1.1.0-kylin-x86_64-lite.tar.gz`（SHA-256: `8cbe2dc14afb74a8296bda9027798f12c3667eb486e541ea50a668d2669ffe79`）
- `TengWangge-1.1.0-kylin-aarch64.tar.gz`（SHA-256: `04144022e4c247070292f7d8648f85bae36576f234eaa493d750b22b7fcfad6b`）

---

## 2026-12-05 · 品质与生态进阶（Phase 3：深色护眼主题 + 紧凑密度 + `Ctrl+K` 全局命令面板）

**主题**：补齐商业级桌面工作台的外观与效率体验——实时双主题/双密度切换、全局命令面板及完整会话持久化

### 主要改动
1. **双主题（浅色工业风 / 深色护眼模式）与双密度（标准 / 紧凑）动态切换**（`src/shell/theme.{h,cpp}`、`src/shell/resources/theme.qss`、`src/shell/main_window.{h,cpp}`）
   - 新增 `ThemeMode::{Light, Dark}` 与 `UiDensity::{Standard, Compact}`，收口所有 QSS 语义 Token（含 `successSoft`/`dangerBorder`/`onPrimary`/`rowHeight`/`btnPadV`），支持顶栏按钮或 `Ctrl+Shift+T` 一键实时换肤；
   - `SessionState` 持久化 `appearance/theme` 与 `appearance/density`，重启自动恢复。
2. **`Ctrl+K` 升级为「工具 + 全局命令」双模命令面板**（`src/shell/quick_launcher.{h,cpp}`、`src/shell/main_window.cpp`）
   - 除支持拼音首字母检索 9 大模块外，内置 6 项全局工作台动作：切换深色/浅色主题、切换紧凑/标准密度、折叠/展开左侧导航栏、显示/隐藏日志、打开工具中心、清空日志。
3. **全量验证**（`tests/ui_tests.cpp`）
   - 新增 `phase3_darkThemeDensityAndCommandPalette` 单测，验证深色紧凑 QSS 100% 展开、命令面板检索与主题/密度重启持久化，麒麟 `x86_64` 与 `ARM64` 均 6/6 CTest 100% 通过。

### 双架构免源码部署包（全量 6/6 CTest + `fcitx-qt5` + SHA-256 校验通过）
- `TengWangge-1.1.0-kylin-x86_64.tar.gz`（SHA-256: `f13563dd8823071ffb9e6c2a81983d63d5b2e63fc33cb6bd087ca3f22ab6bd44`）
- `TengWangge-1.1.0-kylin-x86_64-lite.tar.gz`（SHA-256: `2b79f4a8d5e52c7055776817454ccac2e624dbc3c737eb774b13cf314a7018fe`）
- `TengWangge-1.1.0-kylin-aarch64.tar.gz`（SHA-256: `05556b4b79fd6250fbd3e79c6873bd51f258accae2a9f40fd3fa36894feac34f`）

---

## 2026-12-05 · 主框架布局重构（Phase 2：左侧可折叠导航 + 常用置顶/最近使用 + 44px 多标签顶栏）

**主题**：彻底突破顶部单行工具条 ~9 个模块上限，面向 20~30 个工具模块重构主窗口空间与导航架构（参考 VS Code / DevToys / JetBrains New UI）

### 主要改动
1. **左侧可折叠垂直导航栏**（`src/shell/tool_rail.{h,cpp}`、`src/shell/main_window.{h,cpp}`）
   - 展开态（`188px`）：顶部提供「全部 / 常用 / 最近」三态视图过滤，左侧 3px 主题蓝选中指示条 + 完整中文名 + 置顶星标 `★`，支持右键菜单一键「置顶到常用 / 取消置顶」并弹出非阻塞 Toast 提示；
   - 折叠态（`52px`，快捷键 `Ctrl+B` 或顶栏 `☰`）：切换为 VS Code Activity Bar 风格极窄图标栏，将横向工作区空间最大化；
   - 底部固定「工具中心 (`Ctrl+0`)」入口。
2. **44px 精简多标签顶栏**（`src/shell/main_window.cpp`、`src/shell/resources/theme.qss`）
   - 顶部高度从 `68px` 瘦身至 `44px`，释放纵向工作空间；
   - 中央新增「已打开工具多标签条 (`QTabBar#openToolTabs`)」，支持拖拽排序、关闭标签与一键多工具秒切；右侧保留 `Ctrl+K` 速搜、日志、帮助与退出。
3. **会话状态持久化扩展**（`src/core/shell_config.{h,cpp}`、`tests/ui_tests.cpp`）
   - `SessionState` 新增持久化 `sidebarCollapsed`、`pinnedToolIds`、`recentToolIds`（最多 8 条 MRU）；
   - 新增 `phase2_collapsibleSidebarPinnedRecentAndOpenTabs` 自动化单测，麒麟 `x86_64` 与 `ARM64` 全量 6/6 CTest 100% 通过。

### 双架构免源码部署包（全量 6/6 CTest + `fcitx-qt5` + SHA-256 校验通过）
- `TengWangge-1.1.0-kylin-x86_64.tar.gz`（SHA-256: `d6ecc21edc982c7d35659351deaaecae9ce7d18aced1ef4d170904d1cf54b768`）
- `TengWangge-1.1.0-kylin-x86_64-lite.tar.gz`（SHA-256: `a5614a159610e805900d116b76a7ec97c5e72ea2c1b45ab8b5ec44f0644b9041`）
- `TengWangge-1.1.0-kylin-aarch64.tar.gz`（SHA-256: `2b034d0bbe8482a474026d057bf37d70d1081ada2cc3390baade22cfa2008fcc`）

---

## 2026-12-05 · UI 与扩展基建升级（Phase 1：零依赖 SVG 图标引擎 + 模块元数据与拼音检索 + Toast/InfoBar/EmptyState）

**主题**：面向未来 20+ 工具模块扩展，重构图标系统、统一 9 模块元数据规范、升级 `Ctrl+K` 拼音首字母检索，并补齐共用非阻塞通知与空状态组件库

### 主要改动
1. **零依赖 SVG 矢量图标引擎**（`src/shell/icon_factory.cpp`、`src/shell/resources/icons/*.svg`、`tengwangge_shell.qrc`）
   - 基于 `Qt5::Core` 内置 `QXmlStreamReader` 实现零外部依赖 SVG 渲染引擎，支持双色/多语义动态着色与高分屏缓存；
   - 新增 14 个独立 `.svg` 图标资源（9 大模块一工具一图标 + 5 个语义状态图标），彻底解决原 `high` 三模块复用同一图标的问题，后续新增工具只需放入 `.svg` 资源即可。
2. **统一 9 模块元数据与 `Ctrl+K` 拼音首字母检索**（`src/core/tool_info.h`、`quick_launcher.cpp`、`tool_hub_view.cpp` 及 9 个工具）
   - `ToolInfo` 扩展 `keywords`、`defaultPinned` 与多词 `matchesQuery()`；
   - 清理 `high` 临时后缀为正式产品名（`崩溃分析`、`筛选去重`、`参数检查`，保留 `id` 不变兼容数据目录），补齐分类与拼音首字母关键词（如 `wjdb`、`ptbs`、`bfx`、`sxqz`、`csjc`）。
3. **共用 UI 组件库与按钮层级强化**（`src/shell/page_chrome.{h,cpp}`、`src/shell/resources/theme.qss`、`config_rules_dialog.cpp`）
   - 新增 `ui::showToast()` 非阻塞通知条、`ui::makeInfoBar()` 内联提示条与 `ui::makeEmptyState()` 居中空状态引导卡；
   - 强化 `QPushButton[role="primary"]` 视觉层级，并将 `config_rules_dialog.cpp` 中高频非破坏性成功提示替换为非阻塞 Toast。
4. **全量验证**（`tests/ui_tests.cpp`）
   - 新增 `phase1_svgIconsPinyinSearchAndToastComponents` 单测，麒麟 `x86_64` 与 `ARM64` 均 6/6 CTest 100% 通过。

### 双架构免源码部署包（全量 6/6 CTest + `fcitx-qt5` + SHA-256 校验通过）
- `TengWangge-1.1.0-kylin-x86_64.tar.gz`（SHA-256: `264faf95818cc6a7eac801e9f25085f6fd3082910a9379aa89210c7a27a44a0a`）
- `TengWangge-1.1.0-kylin-x86_64-lite.tar.gz`（SHA-256: `bb158d60f30cfd7f569f82f99058828d315d76454e7b1b577fc238876d818611`）
- `TengWangge-1.1.0-kylin-aarch64.tar.gz`（SHA-256: `58f20cb9f43a5d1855259723a0752e87b8e78db1e54bb2bee3cd34ab638333ec`）

---

## 2026-12-05 · 里程碑版本发布：`tengwangge_v1.1`（`v1.1.0` 正式版）

**主题**：在 `tengwangge_v1.0` 基础上合入 3 个 `high` 版专业工具（共 **9 大内置模块**、**6 项 CTest** 100% 通过），清理全部历史分支并全量审计代码、构建脚本、RPM 规格与全部 Markdown 文档，正式升级版本号至 **`1.1.0`** 并打 Git 发行标签 **`tengwangge_v1.1`**

### 纳入 `tengwangge_v1.1` 的全部 9 大模块
1. **概览（`welcome`）**、**功能导览（`showcase`）**、**文件对比（`compare`）**、**平台部署（`deploy`）**、**任务演示（`task-demo`）**、**本机信息（`sysinfo`）**；
2. **文件分析high（`core-analyze-high`）**：四窗格可拖拽 Linux `core` 崩溃转储文件分析工具；
3. **筛选去重high（`filter-unique-high`）**：多窗格关键字文件过滤与去重工具；
4. **参数检查high（`param-check-high`）**：四窗格 JSON / XML / INI 可视化树形检查与安全编辑器。

### 全量审计与验证
- 统一升级 `CMakeLists.txt`、`scripts/build_arm64_bundle.sh`、`packaging/tengwangge.spec`、`packaging/build_rpm.sh` 版本号至 `1.1.0`；
- 全量核对并同步更新 `README.md`、`docs/ADDING_A_TOOL.md`、`docs/DEPLOYMENT.md`、`docs/CHANGELOG.md`、`docs/ARCHITECTURE.md`；
- 麒麟 `x86_64` 与 openEuler 22.03 `ARM64` 均在 `-Werror` 下零警告编译，**6/6 CTest** 全部通过，`--version` 输出 `1.1.0`，ARM64 无 Qt5 洁净容器 **0 missing libs**。

### `v1.1.0` 双架构免源码正式包（全量 6/6 CTest + `fcitx-qt5` + SHA-256 校验通过）
- `TengWangge-1.1.0-kylin-x86_64.tar.gz`（31 MB，SHA-256: `82e5a30e74953889c3e542b352e81d262ae3220b7940ded3b156af46f2f3a3fb`）
- `TengWangge-1.1.0-kylin-x86_64-lite.tar.gz`（968 KB，SHA-256: `49647ff81b167abc4c345151cf0f17f5de4fce86a960effc22168df02d9fec95`）
- `TengWangge-1.1.0-kylin-aarch64.tar.gz`（38 MB，SHA-256: `4b98a4a0ed2ed76dfd1cec209894808a3ec0f105ee21380c1ab3c44063d6d02b`）

---

## 2026-12-05 · 分支收敛与功能合入（引入 3 个 `high` 版新工具 + 清理全部历史分支）

**主题**：从远程 `origin/cursor/*` 分支精选合入 3 个互补的 `high` 版专业工具（跳过与内置目录对比重复的 MD5 分支与旧 README），全量 6 项 CTest 通过后统一清理本地 23 个 `backup/*` 分支与远程 9 个 `cursor/*` 分支

### 合入的 3 个新模块
1. **`core_analyze_high`（文件分析high）**：来自 `origin/cursor/core-analyze-high-bd9c`，四窗格可拖拽 Linux `core` 崩溃转储文件分析工具（自带 981 行单元测试 `core_analyze_high_tests`）；
2. **`filter_unique_high`（筛选去重high）**：来自 `origin/cursor/filter-unique-high-46cc`，多窗格关键字文件过滤与去重工具（适配顶部全宽主窗口布局，自带 891 行单元测试 `filter_unique_high_tests`）；
3. **`param_check_high`（参数检查high）**：来自 `origin/cursor/param-check-high-8346`，四窗格 JSON / XML / INI 可视化树形检查与安全编辑器（自带 645 行单元测试 `param_check_high_tests`，同步将 `libQt5Concurrent` 纳入全量免源码包）。

### 双架构免源码部署包（全量 6/6 CTest + `fcitx-qt5` + SHA-256 校验通过）
- `TengWangge-1.0.0-kylin-x86_64.tar.gz`（SHA-256: `c71b7343d5c17dc336dbea0596e40ea104559884b55cabe745ada5ad672d61e2`）
- `TengWangge-1.0.0-kylin-x86_64-lite.tar.gz`（SHA-256: `a74fd0f689bdf8cc85c574366ef3c754042f0724c27194018d39aabb9215b1b6`）
- `TengWangge-1.0.0-kylin-aarch64.tar.gz`（SHA-256: `34ced49dadf1f84a474caae746f594406231a9e6d57ed6543a2a210ed85a56b7`）

---

## 2026-12-05 · 里程碑版本发布：`tengwangge_v1.0`（`v1.0.0` 正式基线版）

**主题**：以当前全量功能与 100% 通过的自动化测试为基准，正式升级版本号至 `1.0.0` 并打 Git 发行标签 **`tengwangge_v1.0`**

### 纳入 `tengwangge_v1.0` 的全部 6 大核心模块
1. **概览（`welcome`）**：平台配置总览、模块直达与键盘规范；
2. **功能导览（`showcase`）**：7 大章节预生成中文语音解说 + 麒麟实机截图导览 + 独立离线 HTML5 交互语音演示页（`share/showcase/index.html`）；
3. **文件对比（`compare`）**：Beyond Compare 风格文本并排 1:1 虚拟占位对齐滚动（含中央缩略条视口滑块、当前行双向高亮、底部双行字符级对比栏）、三方合并、INI 语义对比、目录递归与 MD5 核验；
4. **平台部署（`deploy`）**：多级树形流程编排（解压/拷贝/迁移/新建目录/配置修改/数据库脚本执行）、压缩包树形浏览、全格式配置修改（INI/CONF、`/etc/hosts`、任意深层 XML、批量模板序号展开与 `[anchor]` 前清空插入）、全方案「配置总表」与总 CSV 一键导入/导出、特权用户原位覆写、多编码自动保编码读写、达梦 DM8 `disql` / 金仓 `ksql` / Shell / SQLite 批量执行、预检/监控/跨文件一致性校验与事务级回退；
5. **任务演示（`task-demo`）** 与 **本机信息（`sysinfo`）**。

### `v1.0.0` 双架构免源码正式包（全量 CTest + `fcitx-qt5` + SHA-256 校验通过）
- `TengWangge-1.0.0-kylin-x86_64.tar.gz`（31 MB，SHA-256: `5fe316e7d74773ef2193cc40ff5070ce3ffc6e890df15a4230ba5ccd3f3a1b9a`）
- `TengWangge-1.0.0-kylin-x86_64-lite.tar.gz`（774 KB，SHA-256: `613e8906bc7de3878b26a8a1014e73ba71dc88f19177fabeea772fd930e4d65d`）
- `TengWangge-1.0.0-kylin-aarch64.tar.gz`（38 MB，SHA-256: `dbd6e9e24265db2834cc0375477b02f04f6982d8f123032ea7fb79ff621b6b58`）

---

## 2026-12-04 · 第二十八批改进（批量模板增强：已有序号清空重排/顺延续编 + `[{ITEM}]` 置顶或 `[server]` 前清空旧配置插入）

**主题**：完善「批量模板生成」规则的序号冲突策略与节点段放置位置，满足生产配置文件精确排布需求

### 主要改动
1. **`[NODE__NO_NAME]` 等静态索引节已有序号处理**（`deploy_engine.cpp`、`config_rules_dialog.{h,cpp}`）
   - **清空原有序号后重排**（`conflict=replace_all`）：先删除该节下全部原有数字序号行（如 `1=old_1`..`4=old_4`），再按起始序号重新写入，不留陈旧脏序号；
   - **顺着已有最大序号向下排**（`conflict=continue`）：自动扫描该节已有最大数字键（如已有 `1, 2` 则自动从 `3` 开始续编），同步联动 `NODE_NO={INDEX}` 与 `{INDEX}={ITEM}`；
   - **仅覆盖同序号键**（`conflict=overwrite`）：保留不冲突的其他序号。
2. **`[{ITEM}]` 节点段精准放置位置**（`deploy_engine.cpp`、`config_rules_dialog.{h,cpp}`）
   - **放在配置文件最上面**（`pos=top`）：新生成的 `[{ITEM}]` 节点段按顺序置顶写入；
   - **放在指定 `[节]` 前面并清空该节之前全部旧配置**（`pos=replace_before;anchor=server`）：先删除 `[server]` 之前的全部旧配置，再将新生成的 `[{ITEM}]` 段整齐写入 `[server]` 正上方；
   - **放在指定 `[节]` 前面（保留原内容）**（`pos=before;anchor=server`）与 **追加到文件末尾**（`pos=bottom`）。
3. **全链路单测**（`tests/ui_tests.cpp`）
   - 补充 `[server]` 前清空旧配置 + `[NODE__NO_NAME]` 清空重排、顺延序号 + 文件最顶部插入与落盘校验单测，麒麟 `x86_64` 与 `ARM64` 全量 CTest `3/3` 通过。

### 双架构免源码部署包（全量 CTest + `fcitx-qt5` + SHA-256 校验通过）
- 补充支持锚点节名自定义输入及 `${VAR}` 方案变量一键插入与未定义变量预检；
- 修复动态节 `[{ITEM}]` 内含 `{INDEX}=...` 时未扫描该节已有最大序号以及 `raw_block` 模式跳过顺延/清空策略的问题；
- `TengWangge-0.1.0-kylin-x86_64.tar.gz`（SHA-256: `b8ca6cfba5919d0e4a8a83c46e60fe88403fa3bc000b53356fdbb57ee4fd2796`）
- `TengWangge-0.1.0-kylin-x86_64-lite.tar.gz`（SHA-256: `3172a5035ae82ed24e746ae8466da2377c3ce1b6be71e5bcd53782feb757fec6`）
- `TengWangge-0.1.0-kylin-aarch64.tar.gz`（SHA-256: `3371d46ab077800ceaab4f06b36c0f53421c78413306324a70c3ce441c4d8564`）

---

## 2026-12-04 · 第二十七批改进（配置修改新增「批量模板生成」规则与可视化表单：填 A 列清单按序展开配置）

**主题**：在「平台部署 -> 配置修改」中新增 `ConfigFileFormat::BatchTemplate` 批量模板生成规则与可视化「批量模板表单」弹窗，支持填写 A 列清单数据并按顺序自增序号批量生成带固定配置与索引映射的配置段

### 修改前备份
- **本地 Git 备份分支**：`backup/pre-batch-tpl-15bb3a6`

### 主要改动
1. **批量模板展开与按节合并引擎**（`deploy_engine.{h,cpp}`）
   - 新增 `ConfigFileFormat::BatchTemplate = 6` 与 `renderBatchTemplatePreview()`；
   - 支持 `{ITEM}` / `{COL1}`（A 列数据）、`{INDEX}` / `{SEQ}`（按顺序自增序号，支持 `{INDEX:02}` 补零）、`{COL2}` 等扩展列及 `${VAR}` 方案变量；
   - 默认采用 **`INI 按节合并写入`** 模式（`mode=ini_merge`）：自动为每个项生成 `[name_a]` / `[name_b]` / `[name_c]` 独立配置段，并将 `[NODE__NO_NAME]` 等共享索引节智能合并为单一配置节（如 `1=name_a`、`2=name_b`、`3=name_c`），亦支持 `raw_block` 纯文本块逐项追加模式；
   - 全面打通预检、Diff 预览、执行落盘、多编码读写、特权文件覆写、全量校验、字节级回退与总 CSV 导入/导出。
2. **「批量模板表单」可视化弹窗**（`config_rules_dialog.{h,cpp}`）
   - 配置规则弹窗工具栏新增 **`批量模板表单`** 按钮，打开 `BatchTemplateDialog`：左侧表格填写 A 列清单（支持**从 Excel 批量粘贴多行**、实时自动编号与设置起始序号），右上方编辑固定/占位符模板（内置节点示例一键载入），右下方**实时预览最终生成的配置内容**。
3. **全链路单测**（`tests/ui_tests.cpp`）
   - 补充 `name_a/b/c` 节点配置批量展开、`[NODE__NO_NAME]` 合并校验与字节级回退单测，麒麟 `x86_64` 与 `ARM64` 全量 CTest `3/3` 通过。

### 双架构免源码部署包（全量 CTest + `fcitx-qt5` + SHA-256 校验通过）
- `TengWangge-0.1.0-kylin-x86_64.tar.gz`（SHA-256: `804989666f1099dd46ba1ed6bd7f2d6a9f70e081af78652bf3803619445a0106`）
- `TengWangge-0.1.0-kylin-x86_64-lite.tar.gz`（SHA-256: `4c7a9875fb6c2a6c0696885728d77566eb516b67991075cb4e0535d1a46008c9`）
- `TengWangge-0.1.0-kylin-aarch64.tar.gz`（SHA-256: `92ecdb98fa11fb9a3644c99d44611f99b9df4cd7d5d3a023b665c96e8a1d9146`）

---

## 2026-12-04 · 第二十六批改进（文本比较工具彻底修复上下滑动左右错位，全面对齐 Beyond Compare 细节）

**主题**：重构「文件对比 -> 文本对比」为 Beyond Compare 虚拟占位行 1:1 严格对齐视图，彻底解决增删行导致上下滑动左右错位的问题，并补齐多项 Beyond Compare 经典交互细节

### 修改前备份
- **本地 Git 备份分支**：`backup/pre-bc-align-5e548c2`

### 主要改动
1. **虚拟占位行 1:1 严格对齐引擎与无损读写**（`text_compare_page.{h,cpp}`）
   - 在 `DiffCodeEditor` 中引入逐块 `DiffBlockData`（记录真实 1-based 行号与 `isFiller` 虚拟占位标记）：左右两侧统一渲染为完全相同的 `m_diff.rows.size()` 行，单侧缺失行以斜纹灰底占位行补齐、行号栏留空并附带红/蓝/橙 3px 差异色条；
   - 上下滚动条、鼠标滚轮及 F7/F8 跳差异块时，左右两侧以 1:1 相同对齐行号同步滚动，无论增删多少行均逐行像素级对齐；
   - 编辑、MD5 计算、差异块复制与保存文件统一通过 `extractRealText()` 自动剥离虚拟占位空行，绝不污染真实文件内容。
2. **对齐 Beyond Compare 经典交互细节**（`text_compare_page.{h,cpp}`）
   - **中央缩略条实时视口滑块与拖拽定位**：`DiffOverviewBar` 叠加半透明蓝色当前可视视口框，支持点击与按住拖拽平滑定位；
   - **当前行双向同步高亮**：点击或移动任意一侧光标时，另一侧同行同步高亮并联动当前差异块计数；
   - **底部双行字符级细节对比栏**：将当前光标所在左右两行上下紧挨对齐展示并标红字符级差异，便于核对超长配置行。
3. **不等行滚动对齐单测**（`tests/ui_tests.cpp`）
   - 新增 50 行 vs 85 行（中间插入 35 行）对比单测，校验左右视觉块数均为 85、真实文本零污染及滚动至第 65 行后左右垂直滚动值完全一致；麒麟 `x86_64` 与 `ARM64` 全量 CTest `3/3` 通过。

### 双架构免源码部署包（全量 CTest + `fcitx-qt5` + SHA-256 校验通过）
- `TengWangge-0.1.0-kylin-x86_64.tar.gz`（SHA-256: `9c91414d9d108d8efc72ed4251d63854038bcc06711d494751b910534ce60364`）
- `TengWangge-0.1.0-kylin-x86_64-lite.tar.gz`（SHA-256: `67c621a871e85f683ca6ad7c60857ef79565b5dd3639032b441c7e97ed49628c`）
- `TengWangge-0.1.0-kylin-aarch64.tar.gz`（SHA-256: `75f013c1239f424ab98d82ca550354ebb4bb0255c809591036e1f320069d6d4f`）

---

## 2026-12-04 · 第二十五批改进（全功能语音操作演示中心：独立离线 HTML 演示页 + 软件内置「功能导览」工具）

**主题**：双形态交付带预生成中文语音解说的全功能介绍与操作演示界面，覆盖滕王阁全部 7 大核心模块，支持离线大屏汇报培训与客户端内边听边学

### 主要改动
1. **7 大章节预生成中文语音配音与实机截图资产**（`resources/showcase/`）
   - 预生成 7 段 16kHz 单声道标准 `.wav` 中文配音（覆盖工作台总览、文件/目录对比、多级流程编排、全格式配置修改与总表、达梦/金仓 SQL 批量执行、执行监控/校验/回退、系统巡检与双架构交付），配套采集麒麟实机最新界面截图；
2. **独立离线 HTML5 交互演示页**（`resources/showcase/index.html`）
   - 零外部 CDN 依赖，Windows / Mac / 麒麟浏览器双击即开；
   - 支持**一键全程自动语音演示**、动态呼吸热点标注（随解说进度自动点亮）、同步高亮字幕、右侧操作步骤卡片联动、进度拖拽、0.85x–1.5x 倍速、音量控制、全屏模式与键盘快捷键（空格/方向键/`F`）；
3. **滕王阁软件内置「功能导览」模块**（`src/tools/showcase/`、`src/tools/builtin_tools.cpp`）
   - 新增独立内置工具 `ShowcaseTool`（`id = "showcase"`），复用 `paplay` / `aplay` / `pw-play` / `afplay` 原生播放离线 `.wav` 语音（零新增 Qt5Multimedia 运行库依赖）；
   - 支持章节切换、全程自动连播、同步高亮操作步骤、**一键跳转至对应功能模块实战体验**及一键在浏览器打开完整离线演示页；
4. **双架构免源码包随包内置**（`scripts/build_arm64_bundle.sh`）
   - `x86_64` 与 `ARM64` 全量包均自动打包 `share/showcase/`（含完整离线演示网页、7 章节中文语音与实机截图）。

### 双架构免源码部署包（全量 CTest + `fcitx-qt5` + SHA-256 校验通过）
- `TengWangge-0.1.0-kylin-x86_64.tar.gz`（SHA-256: `0e1aa191f37c5ce753e2e4114d957d29d67b89f18ef7457fe92398b00bd3ce78`）
- `TengWangge-0.1.0-kylin-x86_64-lite.tar.gz`（SHA-256: `be4a1599e9c082703fe15887fd97685f1694c6077588e0a295fdaf53c2e513b3`）
- `TengWangge-0.1.0-kylin-aarch64.tar.gz`（SHA-256: `31467093649945e8f12798f3ffc1ad719e46900f40a1dfc7ea3ed0da19ef03fc`）

---

## 2026-12-04 · 第二十四批改进（全方案「配置总表」与总 CSV 一键导入/导出/模板生成）

**主题**：在「平台部署 -> 方案配置」中新增「配置总表」总表单弹窗，支持在一张表或单张总 CSV 中集中管理方案内全部「配置修改」步骤及其所有规则

### 修改前备份
- **本地 Git 备份分支**：`backup/pre-master-cfg-5f958db`

### 主要改动
1. **全方案配置总表与总 CSV 引擎**（`deploy_engine.{h,cpp}`）
   - 新增 `MasterConfigRow` 模型及 `extractAllConfigRows()`、`exportAllConfigsToCsv()`、`exportMasterConfigTemplateCsv()`、`importAllConfigsFromCsv()`、`applyMasterConfigRowsToPlan()`；
   - 支持标准 13 列总 CSV（`流程组,步骤名称,目标文件,执行用户,文件编码,启用,格式,操作,节/路径,键/属性/主机名,新值/IP/注释,附加注释,备注`），默认导出 Excel/WPS 兼容的 `UTF-8-BOM`，导入自动识别 `UTF-8 / UTF-8-BOM / GB18030 / GBK`；
   - 按「流程组 + 目标文件 + 步骤名」自动归组写回方案，支持「合并更新」与「替换全部配置步骤」两种模式，**完整保留解压、新建目录、拷贝、SQL 等其他类型步骤及已缓存的特权会话密码**。
2. **「配置总表」弹窗与一键入口**（`config_rules_dialog.{h,cpp}`、`deploy_config_page.{h,cpp}`）
   - 方案配置页顶部新增 **`配置总表 (N)`** 按钮，打开 `AllConfigsDialog` 集中总表单；
   - 支持按目标文件筛选、全字段关键字实时检索、双击单元格内联编辑、新增/复制/删除行，以及 **「一键导入总 CSV」「一键导出总 CSV」「导出模板 CSV」**（内置 INI/CONF/Hosts/XML/注释示例）。
3. **全链路单测验证**（`tests/ui_tests.cpp`）
   - 补充模板导出/读回、GB18030 编码自动识别、合并/替换归组与非配置步骤保护单测，麒麟 `x86_64` 与 `ARM64` 全量 CTest `3/3` 通过。

### 双架构免源码部署包（全量 CTest + `fcitx-qt5` + SHA-256 校验通过）
- `TengWangge-0.1.0-kylin-x86_64.tar.gz`（SHA-256: `11789545a3f8a66ff64de884a82085ebfd24b23aecb68cf201904fb3dc2fb44e`）
- `TengWangge-0.1.0-kylin-x86_64-lite.tar.gz`（SHA-256: `6d0b49e49b2f4628f9feb06198a8c1afbfbd1e89687968b7553404260e994b44`）
- `TengWangge-0.1.0-kylin-aarch64.tar.gz`（SHA-256: `301f682fba30a51b32e3ed716bb197c6028c81a7eaa7a2c0ac63f2942a7e4da3`）

---

## 2026-12-03 · 第二十三批改进（INI/CONF 新增配置项改为紧密格式 `key=value`）

**主题**：修复 INI/CONF 与 Key=Value 规则在新增配置项时等号两侧多出空格（`key = value`）的问题

### 主要改动
- 修复 [deploy_engine.cpp](file:///Users/Apple/Desktop/work/code/gemini/tengwangge/src/tools/deploy/deploy_engine.cpp)：`SetOrAdd` 新增 INI/CONF 配置行时默认输出无空格紧密格式 `key=value`（已有配置行修改仍原样保留原等号空格样式）；
- 同步更新 [config_rules_dialog.cpp](file:///Users/Apple/Desktop/work/code/gemini/tengwangge/src/tools/deploy/config_rules_dialog.cpp) 落盘预览文案及 [ui_tests.cpp](file:///Users/Apple/Desktop/work/code/gemini/tengwangge/tests/ui_tests.cpp) 单测断言。

### 双架构免源码部署包（全量 CTest + `fcitx-qt5` + SHA-256 校验通过）
- `TengWangge-0.1.0-kylin-x86_64.tar.gz`（SHA-256: `b4c1906e77b14f7f20d916ad6fa1b73172f365ae0093baccada4c9468b7309ba`）
- `TengWangge-0.1.0-kylin-x86_64-lite.tar.gz`（SHA-256: `d0392b71eabe316b941a39f838e2031b5eeda0b0bfe7a88ebecb3a7b4edf237b`）
- `TengWangge-0.1.0-kylin-aarch64.tar.gz`（SHA-256: `168b2c4a3d4b0ac9c4d68c2afb1b06a6ca112992acc24ca94e250059c81d8ecf`）

---

## 2026-12-03 · 第二十二批改进（配置修改支持任意深层多层级 XML 解析、路径条件定位与属性修改）

**主题**：在「平台部署 -> 配置修改」中新增零额外依赖的多层级 XML 解析、路径定位、节点/属性增删改、XML 注释插入、原文件树状读取与落盘/跨文件一致性校验

### 修改前备份
- **本地 Git 备份分支**：`backup/pre-xml-config-e4aefe3`

### 主要改动
1. **零新增运行库依赖的多层级 XML 引擎**（`deploy_engine.{h,cpp}`）
   - 新增 `ConfigFileFormat::Xml = 5`，复用 `Qt5::Core` 内置 `QXmlStreamReader` / `QXmlStreamWriter`（无需引入 `libQt5Xml.so.5`，保持双架构部署包零增量依赖）；
   - 支持任意深度嵌套 XML 文档的完整 DOM 树解析与回写（完整保留 XML 声明、注释、CDATA、处理指令与属性顺序）；
   - 支持类 XPath 节点路径语法：
     - 嵌套节点路径：`Server/Service/Engine/Host/Context`
     - 属性条件定位同名兄弟节点：`Server/Service/Connector[protocol="HTTP/1.1"]`、`Connection[id="primary"]/Host`
     - 下标定位同名兄弟节点（1-based）：`Connection[2]/Port`
     - 修改或删除节点属性（键名以 `@` 开头，如 `@port`、`@maxThreads`）与节点文本（键名留空或填 `#text`）
     - 路径中缺失的中间嵌套节点与属性条件自动创建；支持在指定父节点内或根节点内插入 `<!-- ... -->` XML 注释；
   - 自动格式识别支持按 `*.xml` 扩展名及文件内容探测；结果校验（`verifyConfigStepRules`）与跨文件共享变量一致性校验（`verifyCrossFileSharedVariables`）全面支持 XML。
2. **配置规则弹窗与原文件读取升级**（`config_rules_dialog.cpp`）
   - 「格式:」下拉框新增 `XML 节点/属性`（选择 `.xml` 目标文件时自动切换）；右侧结构化表单实时切换为「节点路径（如 `Server/Service/Connector[protocol="HTTP/1.1"]`）」与「属性/文本（留空改文本，`@属性名` 改属性）」，预览栏实时展示对应 XML 变更片段；
   - 「从原文件读取键」递归遍历整棵 XML 树，自动为同名兄弟节点生成 `[id="..."]` / `[name="..."]` / `[protocol="..."]` / `[2]` 精准路径，并在弹窗顶部新增**关键字实时检索框**，一键过滤深层 XML 的成百上千个节点与属性；
   - CSV 规则导入支持识别 `xml` 格式字段。
3. **5 层嵌套 XML 全链路单测**（`tests/ui_tests.cpp`）
   - 在 `deploy_modifyConfigAndPlanVariables()` 中新增 5 层深层 XML 测试场景，覆盖递归读取键、属性条件/下标修改节点文本与属性、删除属性、自动创建多级新节点、插入 XML 注释、预检、Diff 预览、执行落盘、完整结果校验及字节级原样回退。

### 双架构免源码部署包（全量 CTest + `fcitx-qt5` + SHA-256 校验通过）
- `TengWangge-0.1.0-kylin-x86_64.tar.gz`（SHA-256: `11c75ecefb01caed68ae99418106c96f57e5350fddb6a9a887867e6a72d97263`）
- `TengWangge-0.1.0-kylin-x86_64-lite.tar.gz`（SHA-256: `b3c66d072905a3eae9563fbf1e018a744dc6c3e9ac67f8c086e00b7b2246c6de`）
- `TengWangge-0.1.0-kylin-aarch64.tar.gz`（SHA-256: `e82e4b35233cf7731768ec70039db544b0bbb5d3055058abc8795a741ab80e7b`）

---

## 2026-12-02 · 第二十一批改进（修复冻结列表格与「新增变量」时变量名不可编辑的问题）

**主题**：修复 `FrozenColumnTableWidget` 冻结列浮层禁止编辑导致环境变量弹窗第 1 列（变量名）无法修改的问题

### 主要改动
- 修复 [frozen_views.cpp](file:///Users/Apple/Desktop/work/code/gemini/tengwangge/src/shell/frozen_views.cpp)：`FrozenColumnTableWidget::syncFrozenColumns()` 同步主表的 `editTriggers()` 与焦点策略至冻结列浮层，并新增 `editCell(row, col)` 辅助方法；
- 优化 [config_rules_dialog.cpp](file:///Users/Apple/Desktop/work/code/gemini/tengwangge/src/tools/deploy/config_rules_dialog.cpp)：点击「新增变量」后自动选中新行并立即进入第 1 列（变量名）编辑态，无需额外双击。

### 双架构免源码部署包（全量 CTest + `fcitx-qt5` + SHA-256 校验通过）
- `TengWangge-0.1.0-kylin-x86_64.tar.gz`（SHA-256: `ecdaa75ada4a3ea432000a58c15580f835154c4990cf57c606106252eb596f3c`）
- `TengWangge-0.1.0-kylin-x86_64-lite.tar.gz`（SHA-256: `08074f5e3fdb534a0a9d2f3534fae98d8556abbdc8887b0445b4a3358800883b`）
- `TengWangge-0.1.0-kylin-aarch64.tar.gz`（SHA-256: `6f76d2131ed0b0333583351c0025feee85f6d9ad46982ebc23bb9643c3378313`）

---

## 2026-12-02 · 第二十批改进（配置修改支持多编码保编码读写，CSV 导入/导出支持编码选择）

**主题**：在「配置修改」流程中增加目标文件字符编码设置与 CSV 规则清单导入/导出编码选择，彻底解决 GBK/GB18030 老配置文件及 Excel/WPS 导出 CSV 中文乱码问题

### 修改前备份
- **本地 Git 备份分支**：`backup/pre-cfg-encoding-0cba845`

### 主要改动
1. **配置文件多编码自动识别与保编码读写**（`deploy_engine.{h,cpp}`、`deploy_config_page.{h,cpp}`）
   - 新增 `DeployStep::configEncoding`（配置页「编码:」下拉框），支持：`自动(保原编码)`、`UTF-8`、`UTF-8 BOM`、`GB18030 / GBK`、`ISO-8859-1`；
   - 默认「自动(保原编码)」模式在读取时自动识别 UTF-8 BOM / 严格 UTF-8 / GB18030，**写回时保持原文件编码与 BOM 不变**，确保 GBK 配置文件改完仍是 GBK，且原始字节无损备份与字节级回退；
   - Diff 预览窗口标题实时显示实际读写编码，结果校验与跨文件一致性校验同步按目标编码解码。
2. **CSV 规则清单导入 / 导出编码选择**（`config_rules_dialog.{h,cpp}`）
   - 规则清单弹窗工具栏新增「`CSV: 自动(UTF-8/GBK)` / `UTF-8` / `UTF-8 BOM (Excel)` / `GB18030 / GBK`」编码下拉框：导入 Windows Excel/WPS 保存的 GBK CSV 不乱码，导出默认兼容 Excel/WPS（UTF-8 BOM）或按用户指定编码导出。

### 双架构免源码部署包（全量 CTest + `fcitx-qt5` + SHA-256 校验通过）
- `TengWangge-0.1.0-kylin-x86_64.tar.gz`（SHA-256: `e1211ac843e258c3309e2f2cacad4eec8fd11e60fcebbdb6e86e9447272419b7`）
- `TengWangge-0.1.0-kylin-x86_64-lite.tar.gz`（SHA-256: `7d84ca251f31c8e5c19ca5191f2ead68eb776f355c9cef638712398f38e4d9b1`）
- `TengWangge-0.1.0-kylin-aarch64.tar.gz`（SHA-256: `ae1f0305941944191ce33fc019d6f52acf2cf02849ccbc380eef325209998474`）

---

## 2026-12-02 · 第十九批改进（配置修改流程完善 `root` 等其他用户文件的全链路特权策略）

**主题**：针对 `/etc/hosts`、`0600 root:root` 或 `dmdba` 等其他用户属主的配置文件，打通「读取键 → Diff 预览 → 特权备份 → 原位特权覆写 → 结果校验 → 特权回退」全链路并增加无写权限自动预警

### 修改前备份
- **本地 Git 备份分支**：`backup/pre-cfg-priv-b2aa8b6`

### 主要改动
1. **特权读取与 Diff 预览（兼容 `0600` 受保护文件）**（`deploy_engine.{h,cpp}`、`config_rules_dialog.{h,cpp}`、`deploy_config_page.cpp`）
   - `inspectConfigFileKeys()`、`previewConfigModification()` 与 `verifyConfigStepRules()` 在当前用户无读权限时，自动通过已指定的 `runAsUser`（如 `root`）+ 会话密码以 `cat -- <path>` 读取原文件，使 `0600 root:root` 文件也能正常点选导入键、预览 Diff 与校验。
2. **特权原位覆写与特权回退（保留属主、权限位与麒麟 KYSEC 安全上下文）**（`deploy_engine.cpp`）
   - 执行特权配置修改时直接落盘备份原文件原文，并以指定用户执行 `cat -- <tmp> > <dst>` 原位覆写，完整保留原文件 inode、属主（`uid/gid`）、权限位与 KYSEC/SELinux 安全标签；
   - 修复 `rollbackStep()` 回退特权文件时以当前用户覆盖导致无权限的问题：对特权步骤自动通过 `runShellAsUser()` 执行原位恢复与清理。
3. **无写权限自动识别属主并预警**（`deploy_engine.{h,cpp}`、`deploy_config_page.cpp`）
   - 新增 `fileOwnerName()` 与 `isFileWritableByCurrentUser()`：配置页预览栏与执行前预检自动识别 `/etc/hosts` 等不可写文件的实际属主（如 `root`），提示切换「执行用户」。

### 双架构免源码部署包（全量 CTest + `fcitx-qt5` + SHA-256 校验通过）
- `TengWangge-0.1.0-kylin-x86_64.tar.gz`（SHA-256: `2e7f42a9f47a2c688082edc799eab0c17b93844eeb841263b98cffab1dd99f7d`）
- `TengWangge-0.1.0-kylin-x86_64-lite.tar.gz`（SHA-256: `4621bab6dac68778764eb77e2b431789ad03083edbf542542b045d063d7fa87a`）
- `TengWangge-0.1.0-kylin-aarch64.tar.gz`（SHA-256: `47763ea8ca106e7f43ebe2e20edccf08d6578c42096d26cde85e14e979732e49`）

---

## 2026-12-02 · 第十八批改进（新增 `/etc/hosts` TAB 映射修改、配置规则动态表单与插入注释行）

**主题**：在「平台部署 -> 配置修改」中原生支持 `/etc/hosts` 类 `IP<TAB>主机名` 配置文件，并将规则弹窗升级为「上方总览表 + 下方按格式动态切换的表单编辑器（含实时落盘预览与注释行插入）」

### 修改前备份
- **本地 Git 备份分支**：`backup/pre-hosts-form-625b12c`

### 主要改动
1. **新增 `/etc/hosts`（`ConfigFileFormat::HostsMapping`）映射规则引擎**（`deploy_engine.{h,cpp}`）
   - 原生支持 `IP<TAB>主机名`（左侧 IP + TAB 键 + 右侧主机名，可选空格分隔）的新增、按主机名修改 IP（保留原有 TAB 分隔符、同行其他别名及行尾 `#` 注释）与删除；
   - 支持「从原文件读取键」自动识别 `/etc/hosts` 现有映射，支持执行前 Diff 预览、事务级字节回退、落盘逐项校验以及与其他配置文件共用 `${NODE_IP}` 时的跨文件一致性校验。
2. **新增独立「插入注释行（`ConfigModifyAction::InsertComment`）」与每条规则可选「上方注释行」**（`deploy_engine.{h,cpp}`、`config_rules_dialog.{h,cpp}`）
   - 独立插入注释行支持幂等去重（不重复写入），INI 格式支持插入到指定 `[Section]` 下方；
   - 任意 INI / Key=Value / Hosts 新增或修改规则均可在表单中填写「上方注释行」，落盘时自动在对应项上方补齐 `# ` 注释行。
3. **配置规则弹窗升级为「总览表 + 动态表单联动编辑器」**（`config_rules_dialog.{h,cpp}`）
   - 按所选格式与动作动态切换字段标签（如选择 `Hosts / TAB映射` 时明确显示「IP 地址 (左侧)」与「主机名 (右侧)」），支持一键「插入变量 `${VAR}`」、上移/下移调序与底部实时落盘预览。

### 双架构免源码部署包（全量 CTest + `fcitx-qt5` + SHA-256 校验通过）
- `TengWangge-0.1.0-kylin-x86_64.tar.gz`（SHA-256: `829176cd9f736d23660f7e9b3adc5a748081a4381b687af6eb80b130a74ace74`）
- `TengWangge-0.1.0-kylin-x86_64-lite.tar.gz`（SHA-256: `bd725ea09d1c2b66367e4acfb6373299c43d93dedb2e8cd539c52fb53ab84f4a`）
- `TengWangge-0.1.0-kylin-aarch64.tar.gz`（SHA-256: `2ea970bb5e75e5babc5434e63dce73da461c225b0c99251c827b506409ff37c8`）

---

## 2026-12-02 · 第十七批改进（修复 ARM64 便携包中文输入法插件缺失并固化打包校验）

**主题**：修复 `ARM64` 便携包缺失 `libfcitxplatforminputcontextplugin.so` 导致麒麟桌面无法输入中文的问题，并将打包流程固化为带强制断言的脚本

### 主要改动
- 新增版本受控打包脚本 [build_arm64_bundle.sh](file:///Users/Apple/Desktop/work/code/gemini/tengwangge/scripts/build_arm64_bundle.sh)：在 openEuler 22.03 ARM64 构建时固定安装 `fcitx-qt5`，打包进 `plugins/platforminputcontexts/libfcitxplatforminputcontextplugin.so` 及全部依赖库，并对插件存在性与 `0 missing libs` 做强制断言，杜绝后续迭代遗漏。
- 加固 [TengWangge.sh](file:///Users/Apple/Desktop/work/code/gemini/tengwangge/scripts/TengWangge.sh)：当 `QT_IM_MODULE` 为空或为 `xim` 且检测到 `fcitx`/`fcitx5` 进程时自动切换为原生 `fcitx`/`fcitx5` 模块。

### 双架构免源码部署包（SHA-256 校验通过）
- `TengWangge-0.1.0-kylin-x86_64.tar.gz`（SHA-256: `7990ce465529fbc53e17440d3a9d638ca7fdff5d2135bd520bfe4ec12ede6ef0`）
- `TengWangge-0.1.0-kylin-x86_64-lite.tar.gz`（SHA-256: `3ef4692fa0a8d00682354c1590db2cb38bcc86722eb9c4ecfcbc593a24976496`）
- `TengWangge-0.1.0-kylin-aarch64.tar.gz`（SHA-256: `cdb75701af1eb0561846f31197be7609a238f2c7230a066451af31e0f594661f`）

---

## 2026-12-02 · 第十六批改进（多配置文件共享参数一致性校验 + 平台部署第三步「达梦 disql / 金仓 ksql / Shell SQL 执行」）

**主题**：完善多配置文件共享参数联动与跨文件一致性自动校验；完整落地平台部署第三步「数据库/SQL 与 `disql` Shell 脚本批量执行」

### 修改前备份
- **本地 Git 备份分支**：`backup/pre-batch-b-4723d03`

### 主要改动
1. **多配置文件共享参数联动与跨文件一致性校验**（`config_rules_dialog.{h,cpp}`、`deploy_engine.{h,cpp}`）
   - 规则清单弹窗新增「**插入变量**」下拉菜单，一键填入方案级 `${VAR}`，避免多文件手打拼写不一致；
   - 方案环境变量弹窗新增「**跨文件引用追踪**」列，实时显示每个变量被哪些配置文件与步骤引用；
   - 执行前预检自动拦截未定义的 `${VAR}` 引用；执行后「结果校验」页自动对被 ≥2 个配置文件引用的共享变量执行**跨文件一致性交叉核验**，任一文件偏离立即标红定位。
2. **平台部署第三步「数据库 / SQL 与 `disql` Shell 脚本执行」（`StepType::ExecuteSql`）**（`deploy_engine.{h,cpp}`、`db_sql_dialog.{h,cpp}`、`deploy_config_page.{h,cpp}`、`deploy_execute_page.{h,cpp}`）
   - **方案级数据源管理（`DeployPlan::dbProfiles`）**：集中维护多步骤共用的数据库连接，密码 `*` 防窥且仅会话内存缓存、绝不落盘 JSON；支持「测试连接 / 探测客户端」；
   - **达梦 DM8 (`disql`) 原生适配**：自动探测 `$DM_HOME/bin/disql`、`/opt/dmdbms/bin/disql` 等路径并补齐 `LD_LIBRARY_PATH`；通过 `disql /nolog` + stdin `CONN user/"pwd"@host:port` 隐藏命令行密码；自动注入 `WHENEVER SQLERROR EXIT SQL.SQLCODE` 并结合 `[-XXXX]:` 错误码正则双重判定，彻底杜绝假阳性；
   - **Shell 脚本（含内部调用 `disql`）模式**：自动向子进程注入 `DM_HOME`、`DISQL_BIN`、`DB_HOST`、`DB_PORT`、`DB_NAME`、`DB_USER`、`DB_PWD` 及全部方案级 `${VAR}` 环境变量，并支持指定系统用户（如 `dmdba`/`root`）执行与 `disql` 输出错误捕获；
   - **人大金仓 (`ksql`) / SQLite3 / 自定义 CLI 扩展**：支持 `PGPASSWORD` + `ON_ERROR_STOP=1`、零依赖 SQLite3 与可扩展命令模板；
   - **批量编排、风险防控与闭环验证**：支持整目录扫描导入并按**自然版本号排序**（`V1.0.2.sql` < `V1.0.10.sql`）、UTF-8/GB18030 自动编码识别、高危 SQL（`DROP`/`TRUNCATE`/无 `WHERE` `DELETE`/`UPDATE`）预检标红、执行后 **SQL 校验断言**（并入结果校验页）以及**配对回退脚本**事务级回退；
   - 演示方案升级为 **5 大流程 / 7 子步骤**（含 `fileA.ini` + `app.conf` 共享 `${NODE_HOST}` 跨文件一致校验，以及 SQLite3 真实多 `.sql` 执行、断言校验与配对回退，同时预置达梦 DM8 主库模板数据源）。

### 双架构免源码部署包（全量 CTest + SHA-256 校验通过）
- `TengWangge-0.1.0-kylin-x86_64.tar.gz`（SHA-256: `d309185340c3ce4f7ba9a3c104ce6e1c5d15931fa977da775a395205317672b8`）
- `TengWangge-0.1.0-kylin-x86_64-lite.tar.gz`（SHA-256: `bb6594ac84be8d5902bb7f9a7abe5bdde3c038f270da52ea1688955c4014ccca`）
- `TengWangge-0.1.0-kylin-aarch64.tar.gz`（SHA-256: `3e9794be08067b829292a78f6b9ab102efc0fdb46653ddf46bee3f7ddb84dd69`）

---

## 2026-12-01 · 第十五批改进（平台部署第二步「配置文件修改」与方案级环境变量）

**主题**：在「平台部署」中完整落地第二步「配置文件修改 (`ModifyConfig`)」与方案级环境变量（`${VAR}`），提供结构化规则清单、从原文件点选读取、执行前并排 Diff 预览、逐项结果校验与事务级字节还原回退

### 修改前备份
- **本地 Git 备份分支**：`backup/pre-modify-config-12e5e4a`

### 主要改动
1. **方案级环境变量 (`DeployPlan::variables`)**（`deploy_engine.{h,cpp}`、`config_rules_dialog.{h,cpp}`、`deploy_config_page.{h,cpp}`）
   - 支持在方案顶部点击「环境变量」维护本机/现场参数（如 `${NODE_HOST}`、`${APP_PORT}`），可在路径及配置规则目标值中统一引用，换机部署只需改一处变量即可复用整套方案。
2. **「配置修改 (`StepType::ModifyConfig`)」引擎与结构化规则清单**（`deploy_engine.{h,cpp}`、`config_rules_dialog.{h,cpp}`）
   - 支持 4 种修改格式：`INI (Section/Key)`、`Key-Value (.conf/.properties/.env)`、`文本替换`、`正则替换`，以及 3 种动作：`修改或新增`、`仅修改已有`、`删除键`；
   - **保注释保排版**：修改 INI/Key-Value 时完整保留原有注释（`#`/`;`）、空行、键顺序与等号风格，不破坏运维配置文件原貌；
   - **从原文件读取键**：支持一键扫描目标配置文件并弹窗勾选导入待改项，同时支持 CSV 规则清单导入/导出；
   - **执行前并排 Diff 预览**：内存中实时推演修改结果，高亮展示改前/改后对比与逐条变更明细；
   - **特权写入与事务级回退**：支持指定系统用户（如 `root`）修改系统配置文件；执行前自动备份原文件，单步/全部回退可字节级无损还原。
3. **逐项结果校验与演示方案升级**（`deploy_engine.cpp`、`deploy_verify_page.cpp`）
   - 全量/单步结果校验自动标注被配置修改步骤改写的前置文件拷贝为「已覆盖」，并对每条启用的配置规则逐项校验落盘后的实际值是否与预期一致；
   - 升级「示例」演示方案为 4 大流程 / 5 子步骤（含 `${NODE_HOST}`/`${APP_PORT}` 与 `fileA.ini` 参数修改），支持「示例回退」一键还原。

### 双架构免源码部署包（全量 CTest + SHA-256 校验通过）
- `TengWangge-0.1.0-kylin-x86_64.tar.gz`（SHA-256: `dfb74ffec965af4637ea1691b9dcdfe3ebe297dd04d3059ef4cb3925121dd2a0`）
- `TengWangge-0.1.0-kylin-x86_64-lite.tar.gz`（SHA-256: `5b8de8e567b3cd1e558a864f618188dace659b1eada5be8b8a685daffd01e64a`）
- `TengWangge-0.1.0-kylin-aarch64.tar.gz`（SHA-256: `5ee2e528b3332274b255d6deb9277375c6cf7c5570816c08784703bb7eec4721`）

---

## 2026-12-01 · 第十四批改进（新增「新建目录」部署流程）

**主题**：在「平台部署」中新增「新建目录 (`mkdir -p`)」步骤类型，支持递归幂等创建、指定系统用户创建、精准安全回退与结果校验

### 修改前备份
- **本地 Git 备份分支**：`backup/pre-mkdir-2bdcfdd`

### 主要改动
- 新增 `StepType::CreateDirectory`（`新建目录 (mkdir)`，[deploy_engine.h](file:///Users/Apple/Desktop/work/code/gemini/tengwangge/src/tools/deploy/deploy_engine.h) / `deploy_engine.cpp` / `deploy_config_page.cpp`）：
  - 支持多级目录递归创建（`mkdir -p`），目录已存在时幂等成功不报错；
  - 支持指定执行用户（如 `root`）与密码 `*` 防窥（用于 `/opt`、`/var`、`/etc` 等系统目录），支持 `${EXTRACT_DIR}` 变量与单步遇错策略；
  - **精准安全回退**：执行前仅记录本次实际新建的目录层级，回退时自深向浅仅用 `rmdir` 移除本次新建的空目录，绝不误删原有父目录或非空目录；
  - 预检自动免检源路径，结果校验自动核验目录是否存在。

### 双架构免源码部署包（全量 CTest + SHA-256 校验通过）
- `TengWangge-0.1.0-kylin-x86_64.tar.gz`（SHA-256: `fc438f16bccff7830c780c4524199945020c692e420878c92b1f191c5c0c1e1e`）
- `TengWangge-0.1.0-kylin-x86_64-lite.tar.gz`（SHA-256: `bc8c332de7e652d28a18e4bf9f7d2db3601d2b4a69084a9871f665d83541cb1f`）
- `TengWangge-0.1.0-kylin-aarch64.tar.gz`（SHA-256: `325b91af0c9e1baef4ff595d60f4675b249efc50127422bc48c593d146394fab`）

---

## 2026-12-01 · 第十三批改进（大流程/子流程复制粘贴、指定用户提权拷贝与目录迁移 mv）

**主题**：完善「平台部署」大规模编排效率与跨用户特权部署能力

### 修改前备份
- **本地 Git 备份分支**：`backup/pre-batch13-73c60a0`

### 主要改动
1. **大流程 / 子流程递归复制粘贴**（`deploy_engine.{h,cpp}`、`deploy_config_page.{h,cpp}`）
   - 新增 `cloneStepWithNewIds()` 深度克隆大流程及其全部多层嵌套子步骤并自动分配唯一 ID，支持工具栏「复制 / 粘贴」按钮及 `Ctrl+C / Ctrl+V` 快捷键；选中大流程粘贴子流程时自动追加到该大流程内，同级粘贴自动紧随当前节点之后。
2. **指定系统用户执行（支持 `root` 等，默认当前用户免密，密码 `*` 防窥且绝不落盘）**（`deploy_engine.{h,cpp}`、`deploy_config_page.{h,cpp}`、`deploy_execute_page.{h,cpp}`）
   - 「目录拷贝」「文件拷贝」「目录迁移」均支持指定执行用户（可下拉选择当前用户/`root` 或手动输入任意用户名）；默认当前用户免密直接执行，其他用户开启密码防窥输入框（`*` 遮蔽）。
   - **安全设计**：`plans.json` 仅保存用户名，密码**仅在会话内存缓存，绝不落盘或写入日志**；新会话执行时若未输入过密码，自动弹窗防窥录入一次并会话内复用。
   - **双通道提权**：底层优先通过纯 libc POSIX 伪终端（`posix_openpt`）调用 `su <user> -c`（兼容非 `sudoers` 的麒麟环境使用 `root` 密码），认证失败时自动回退 `sudo -S -u <user>`。
3. **新增「目录迁移 (mv)」流程与原子回退**（`deploy_engine.{h,cpp}`、`deploy_config_page.cpp`）
   - 新增 `StepType::MoveDirectory`（支持「连同源目录名」与「合并目录内容」双模式）：同文件系统优先 O(1) 原子 `rename()`，跨分区自动回退带属性拷贝 + 删除源目录，并支持事务级单步/全部回退与结果校验。

### 双架构免源码部署包（全量 CTest + SHA-256 校验通过）
- `TengWangge-0.1.0-kylin-x86_64.tar.gz`（SHA-256: `7d64318cf815e3386073963990d18af7d52f0f9f97e81a7728b7f5c7cc2072d3`）
- `TengWangge-0.1.0-kylin-x86_64-lite.tar.gz`（SHA-256: `b453b77478443bf31d1789095f600d0c9d738890794fd1803973c39e6d3a2e3c`）
- `TengWangge-0.1.0-kylin-aarch64.tar.gz`（SHA-256: `f36f70da0bbc242560ce396f38fc221698ab8082dcfe72c755f256284e0de6da`）

---

## 2026-11-30 · 第十二批改进（POSIX 全属性拷贝、全平台冻结列可调树表、字体统一与全功能示例回退）

**主题**：全面拉齐文件拷贝属性保留、全平台所有表格/树表交互体验以及所有功能页面的「示例 / 示例回退」闭环

### 修改前备份
- **本地 Git 备份分支**：`backup/pre-batch12-cfa0c64`

### 主要改动
1. **POSIX 全属性保留拷贝**（`deploy_engine.cpp`、`compare_engine.cpp`）
   - 新增 `copyPosixAttributes()`，基于 `lstat()` + `chmod(07777)` + `utimensat(..., AT_SYMLINK_NOFOLLOW)`（纳秒级 `atime`/`mtime`，兼容软链接）+ 尽力 `lchown()`（非 root 自动静默忽略 `EPERM`）。
   - 覆盖 `CopyFile`、`CopyDirectory`（目录权限与 `mtime` 按自底向上逆序还原，防止写文件冲掉目录时间戳）、`backupExistingTarget`、`rollbackStep` 与目录比对同步拷贝。
2. **修复冻结列字体不一致**（`src/shell/resources/theme.qss`、`src/shell/frozen_views.cpp`）
   - 将 QSS 规则由 `QTableWidget, QTreeWidget` 扩展至 `QTableView, QTreeView, QTableWidget, QTreeWidget` 并统一 `font-size: 12px` 与行高，同时同步冻结覆盖视图字体，彻底消除 `层级 / 流程名称` 与其余列字号差异。
3. **全平台列表统一升级（全列自由调宽 + 滚动条 + 冻结列/表头）**（新增 `src/shell/frozen_views.{h,cpp}`、`page_chrome.cpp` 及全部工具页）
   - 将 `FrozenColumnTreeWidget` 提升至平台层并新增 `FrozenColumnTableWidget`，全平台所有表格/树表（部署配置/执行/校验/压缩包树、目录/文本/INI/三方合并比对、本机信息、任务演示、概览与工具中心）全部启用全列 `Interactive` 自由拖拽调宽、像素级横纵滚动条及左侧关键列冻结。
4. **全功能补齐「示例」与「示例回退」**（`deploy_config_page`、`folder_compare_page`、`text_compare_page`、`ini_compare_page`、`three_way_merge_page`）
   - 所有 5 个带「示例」的交互页面均新增载入前状态快照与 **「示例回退」** 按钮，一键恢复载入示例前的方案/路径/文本并清理示例临时目录。

### 双架构免源码部署包（全量 CTest + SHA-256 校验通过）
- `TengWangge-0.1.0-kylin-x86_64.tar.gz`（SHA-256: `33807f8d7e6528baa240128cf70d19d50b455cdafe3cbbe947018afb3ee2a965`）
- `TengWangge-0.1.0-kylin-x86_64-lite.tar.gz`（SHA-256: `e344aeea5fac3bd4c73863475ca3dcfb78fba05776c471f6eaba9098360ade11`）
- `TengWangge-0.1.0-kylin-aarch64.tar.gz`（SHA-256: `d9ccad7e1a5e80385f2d93e071f8acfb6ebefb4a1af2a8e9c418fcc1c29d5b25`）

---

## 2026-11-30 · 第十一批改进（平台部署大规模编排、冻结列树表、事务级回退与单步遇错策略）

**主题**：针对几十上百流程的实际生产部署场景，全面升级「平台部署」配置页与执行页的易用性与事务安全性

### 修改前备份
- **本地 Git 备份分支**：`backup/pre-deploy-v3-cd0fa56`

### 主要改动
1. **默认目录拷贝方式改为「连同源目录名一起拷贝」**（`deploy_engine.{h,cpp}`、`deploy_config_page.cpp`）
   - `DeployStep::dirCopyMode`、JSON 缺省值与界面下拉框默认首选项均改为 `DirCopyMode::IncludeSelf`（兼容旧方案显式保存的 `MergeContents`）。
2. **流程配置冻结列全可调树表**（新增 `frozen_column_tree.{h,cpp}`、`deploy_config_page.{h,cpp}`）
   - 所有 7 列（`层级 / 流程名称`、`启用`、`类型`、`源路径`、`目标路径`、`拷贝/覆写`、`遇错策略`）均支持自由拖拽调宽，超长自动出现横纵像素级滚动条；横向滚动时固定左侧前 2 列（`层级 / 流程名称` + `启用`），纵向滚动时表头行固定不动。
3. **高密度可折叠可视化流程图（适配几十上百流程）**（`deploy_flow_widget.{h,cpp}`、`deploy_execute_page.{h,cpp}`）
   - 卡片默认采用紧凑尺寸（`142×48px`）并在每个大流程组内按视口宽度自动多行换行，提供「视图：紧凑/详细」「全部折叠」「全部展开」控制栏，点击任意大流程标题栏可单独折叠/展开（折叠态显示步数与成功/失败/回退统计），悬停节点显示完整路径与耗时；流程图区放入上下可拖拽分栏并支持纵向滚动。
4. **事务级单步回退与全部逆序回退（LIFO）**（`deploy_engine.{h,cpp}`、`deploy_execute_page.{h,cpp}`）
   - 每个步骤执行时独立归档该步覆盖前原文件（`step_<N>` 子目录）并记录全部新增/覆盖清单；支持「单步回退」与「全部回退」（按执行逆序逐层恢复被覆盖的原文件、删除新增文件并清理空目录），多步覆盖同一文件亦可逐层精准还原。
5. **单步骤独立遇错策略（遇错终止 / 遇错跳过）**（`deploy_engine.{h,cpp}`、`deploy_config_page.{h,cpp}`、`deploy_execute_page.cpp`）
   - 每个执行步骤支持独立配置 `遇错终止`（默认）或 `遇错跳过`，全量执行遇错时按当前步骤策略决定停止或记录告警并继续后续流程。

### 双架构免源码部署包（全量 CTest + SHA-256 校验通过）
- `TengWangge-0.1.0-kylin-x86_64.tar.gz`（SHA-256: `d3fa31c93bf8a5341431427a59cef9c82f89a817aab519971d16d29ba616a240`）
- `TengWangge-0.1.0-kylin-x86_64-lite.tar.gz`（SHA-256: `6a9829460724db17d2dded7312c7c3c4cd56a1ae8f6b835767465e11dc1975d4`）
- `TengWangge-0.1.0-kylin-aarch64.tar.gz`（SHA-256: `375f8c48583f5431a8b599b6a6b9783a0932ad3a2de738f8f49bf6d2d4f363f7`）

---

## 2026-11-30 · 第十批改进（多层级大流程/子流程编排 + 麒麟中文输入法修复）

**主题**：响应麒麟 ARM64 实测反馈，解决便携包无法切换中文输入法问题，并将「平台部署」流程配置升级为支持任意多层嵌套的「大流程 → 子流程」树形编排与分组流程图

### 修改前备份
- **本地 Git 备份分支**：`backup/pre-ime-multilevel-15dad4d`

### 主要改动
1. **麒麟中文输入法全链路修复**（`src/app/main.cpp`、`scripts/TengWangge.sh`）
   - 定位根因：麒麟 3.5 默认使用 `fcitx`（插件位于 `/usr/lib64/qt5/pluginsks/platforminputcontexts/`），此前便携包 `plugins/platforminputcontexts/` 缺失 `libfcitxplatforminputcontextplugin.so` 且启动脚本覆盖了 `QT_PLUGIN_PATH`。
   - `main.cpp` 与 `scripts/TengWangge.sh` 新增 `QT_IM_MODULE` 自动探测（`fcitx5 / fcitx / ibus`）及系统 Qt5 插件路径追加；双架构免源码包同步打入 `libfcitxplatforminputcontextplugin.so` 及 `libibusplatforminputcontextplugin.so`。
2. **多层级嵌套部署流程（大流程包含小流程）**（`src/tools/deploy/deploy_engine.{h,cpp}`、`deploy_config_page.{h,cpp}`、`deploy_flow_widget.{h,cpp}`、`deploy_execute_page.cpp`、`deploy_verify_page.cpp`）
   - `StepType` 新增 `Group`（流程组/大流程），`DeployStep` 新增递归 `children` 字段，支持两层及任意多层嵌套（100% 兼容旧版扁平 JSON 方案）。
   - 引擎新增 `flattenPlanSteps()` 递归展平与层级编号（`1.1`、`2.1`、`2.2`、`3.1`），禁用父级大流程时自动跳过全部子步骤；演示方案升级为 3 大流程 / 4 子步骤结构。
   - **流程配置页**升级为 `QTreeWidget` 树形编排，提供「新增大流程」「嵌套子组」「新增子流程」「上移/下移/删除」；选中流程组时底部属性卡片自动切换为精简组编辑模式。
   - **可视化流程图**新增顶层大流程虚线分组外框与阶段标题，子步骤卡片与执行明细、结果校验明细均展示层级编号与所属大流程。

### 麒麟实机验证结果（KylinSec OS 3.5 / GCC 10.3.1 / Qt 5.15.2）
- `cmake --build --preset release`：`-Wall -Wextra -Wpedantic -Werror` 零警告通过。
- `QT_QPA_PLATFORM=offscreen ctest --preset release`：`core_tests`、`core_layering`、`ui_tests` 全部 100% 通过。
- 实机截图核验 `deploy-config.png`（树形 3 大流程/4 子步骤）、`deploy-execute.png`（分组框流程图）与 `deploy-verify.png`（`#2.1` 被 `#2.2` 覆盖推演），布局无溢出。
- **解压预检与解压路径联动选择**（响应最新反馈）：
  - 引擎新增 `inspectArchiveLayout()`，解析压缩包解压后的顶层目录名、所有子目录与文件清单；
  - 配置页「解压缩」步骤新增「预检包内容」按钮，选择/载入压缩包时自动预检并在预览条直接列出解压后的目录名与文件名（悬停展示完整清单）；
  - 配置页「目录拷贝」「文件拷贝」源路径新增「从解压选择 ▾」下拉菜单，自动列出前置解压步骤产出目录（如 `${EXTRACT_DIR}/dirA`、`${EXTRACT_DIR}/dirB`）或文件清单供点选。
- **大包树形检索与一键解压/删除解压**（适配几千个文件的大型安装包）：
  - `inspectArchiveLayout()` 增加按 `(规范路径, 文件大小, 修改时间)` 的线程安全内存缓存，反复点选秒开；新增 `isSafeCleanableDir()` 拦截 `/`、`/usr`、`/home/<user>` 等系统路径防止误删。
  - 新增 `ArchiveTreeDialog`（`src/tools/deploy/archive_tree_dialog.{h,cpp}`）：支持几千个文件大包按目录折叠、统计各目录文件数、实时关键字过滤；「预检包内容」弹窗浏览全部目录/文件，「从解压选择」在目录拷贝模式仅列目录节点、文件拷贝模式列目录+文件。
  - 「解压缩」步骤在「预检包内容」后新增 **「解压」**（后台异步立即解压到目标目录）与 **「删除解压」**（带安全校验与二次确认递归清理）；后续拷贝步骤点「浏览」时自动定位到已解压的目标目录。
- **修复「点到平台部署卡死」问题（64KB 管道死锁 + 主线程异步化）**：
  - 修复 `deploy_engine.cpp` 中 `runProcessWithCancel()` 未在等待循环内实时排空 `stdout/stderr` 导致的 64KB Linux 管道缓冲永久死锁（大压缩包 `tar -tf` 输出超 64KB 时永久挂起）；新增 `tryGetCachedArchiveLayout()` 0ms 缓存查询接口与 2,600 文件大包防死锁回归测试。
  - 修复 `deploy_config_page.cpp` 进入页面/切换步骤时在 UI 主线程同步拉起 `tar/unzip` 的阻塞问题：进入页面仅读内存缓存（0ms），点击「预检包内容」「从解压选择」「解压」「删除解压」均通过 `TaskRunner` 后台异步执行且支持取消。
- **双架构免源码包已同步刷新**（含 `bin/qt.conf` 严格插件隔离与大包异步防死锁修复，双架构均内置 `fcitx` / `ibus` 输入法插件，详见 [docs/DEPLOYMENT.md](DEPLOYMENT.md)）：
  - `TengWangge-0.1.0-kylin-x86_64.tar.gz`（SHA-256: `bba7747df8e1c4b9a67874df371127ec3a0ad66ff21090fb37f0b1bd77e71d4b`）
  - `TengWangge-0.1.0-kylin-x86_64-lite.tar.gz`（SHA-256: `d85cb1305504eeb01eb573ba930ea0a5073783eafdf9578fd459ef652dc714b5`）
  - `TengWangge-0.1.0-kylin-aarch64.tar.gz`（SHA-256: `35b9adee78236107ed4699eb92c9da29b0ae786d353044cebf82479c89ba6a28`）

---

## 2026-11-28 · 第九批改进（新增「平台部署」可配置化软件部署工具）

**主题**：新增独立工具模块「平台部署」（`id = deploy`，分类：`部署运维`），支持部署流程可视化配置、全量/单步可视化流程图执行与日志监控、以及支持跨步骤同名文件覆盖推演的 MD5 全量/单步校验

### 修改前备份
- **本地 Git 备份分支**：`backup/pre-deploy-8c5f1c5`
- **本地归档**：`/Users/Apple/Desktop/work/code/gemini/backups/tengwangge_pre_deploy_8c5f1c5.bundle`
- **麒麟远程备份**：`/home/nusp/TengWangge_backups/TengWangge_gemini_pre_deploy_8c5f1c5.tar.gz`

### 主要改动
1. **纯 Qt Core 部署引擎**（`src/tools/deploy/deploy_engine.{h,cpp}`）
   - 支持三种可扩展流程类型：`解压缩`（`.tar.gz/.tgz/.tar/.tar.bz2/.tar.xz/.zip`，解压前拦截 `../` 路径穿越）、`目录拷贝`（支持「合并目录内容」与「连同源目录名」双模式）、`文件拷贝`。
   - 支持 `${EXTRACT_DIR}` 方案变量自动解析、保留 Linux 文件可执行权限（`+x`）与软链接、覆盖已有文件前自动归档备份到 `<dataDir>/deploy/backups/<run_id>/`、执行前预检（`preflightCheck`）及 JSON 方案持久化与导入/导出。
   - **全量校验（Last-Writer-Wins 覆盖推演）**：按步骤顺序在内存中推演每个目标路径的最终胜出源，比对磁盘实际 32 位 MD5（或软链接目标）；被后续步骤覆盖的旧版本标为 `已被覆盖（由步骤 #N 覆盖）` 不误报失败。
   - **单步校验**：核对指定步骤的 `源 → 目标`，若后续步骤存在同名覆盖则自动标注提示，支持导出校验报告。
   - 内置 `createSampleDeployPlan()`，一键在隔离目录生成含真实 `a.tar.gz` 与跨步骤同名 `app.conf` 覆盖场景的 4 步可运行演示方案。
2. **可视化流程图与三页协作界面**（`src/tools/deploy/{deploy_flow_widget,deploy_config_page,deploy_execute_page,deploy_verify_page,deploy_tool}.{h,cpp}`、`src/shell/icon_factory.cpp`）
   - **流程配置页**：左侧多方案列表（新建/删除/示例/JSON 导入导出）+ 右侧步骤编排表（新增/上移/下移/删除）+ 底部动态属性表单与实时落盘路径预览。
   - **可视化执行页**：SCADA 风格节点流程图（状态色条、有向连线、起止时间、耗时、文件数、点击选中节点）+ 支持执行前预检、全量执行、单步推进、执行选中步骤、停止、重置及实时执行日志导出。
   - **结果校验页**：全量覆盖推演校验 / 单步校验 + KPI 汇总条（`总计 / 通过(率%) / 不一致 / 缺失 / 已覆盖 / 耗时`）+ 逐文件 32 位 MD5 明细表与报告导出。
   - `IconFactory` 新增 `deploy` 与 `play` 矢量图标，工具注册至 `builtin_tools.cpp`。
3. **自动化测试**（`tests/ui_tests.cpp`）
   - 新增 `deploy_engineExecuteAndOverrideVerify` 与 `deploy_uiWorkflowAndScreenshots`，完整验证预检、JSON 持久化、4 步执行与 `+x` 权限保留、跨步骤覆盖推演全量校验、单步覆盖提示及篡改后 MD5 捕获。

### 麒麟实机验证结果（KylinSec OS 3.5 / GCC 10.3.1 / Qt 5.15.2）
- `cmake --preset release && cmake --build --preset release`：`-Wall -Wextra -Wpedantic -Werror` 零警告通过。
- `QT_QPA_PLATFORM=offscreen ctest --preset release`：`core_tests` **48/48**、`core_layering`、`ui_tests` **50/50** 全部通过。
- 实机截图视觉核验 `deploy-config.png`、`deploy-execute.png`、`deploy-verify.png`，修复配置页表单换行与流程图画刷残留后布局清晰无溢出。
- **双架构免源码包已刷新**（基于 commit `43e3502`，详见 [docs/DEPLOYMENT.md](DEPLOYMENT.md)）：
  - `TengWangge-0.1.0-kylin-x86_64.tar.gz`（SHA-256: `bad1fbd37ad7c902cac00a4e4172898ae14a31d9b843d0df520ca8709c9f06e0`）
  - `TengWangge-0.1.0-kylin-x86_64-lite.tar.gz`（SHA-256: `f9b24a5b146b288629c41d6757edd01f3e25ec7098e59a86dfb8aeac41b288fd`）
  - `TengWangge-0.1.0-kylin-aarch64.tar.gz`（SHA-256: `f03852776a1353e60d8f38e94b727566d387a0d11bd00ec6dd8d37a4ceff61ae`）

---

## 2026-11-28 · 第八批改进（比较工具可视化汇总条 + MD5 值比对）

**主题**：为「文件对比」四个子页（文件夹比较、文本比较、INI 配置比较、三方合并）增加统一语义配色的可视化汇总统计条，并全链路新增 MD5 校验值比对能力

### 修改前备份
- **本地 Git 备份分支**：`backup/pre-cmp-md5-3719c71`
- **本地归档**：`/Users/Apple/Desktop/work/code/gemini/backups/tengwangge_pre_cmp_md5_3719c71.{bundle,tar.gz}`
- **麒麟远程备份**：`/home/nusp/TengWangge_backups/TengWangge_gemini_pre_cmp_md5_3719c71.tar.gz`

### 主要改动
1. **比较引擎新增 MD5 计算与耗时统计**（`src/tools/compare/compare_engine.{h,cpp}`）
   - 新增 `computeBytesMd5`、`computeTextMd5`、`computeFileMd5`（流式 64KB 分块计算，支持大文件，输出 32 位小写十六进制 MD5）。
   - `FolderCompareMode` 新增 `ContentMd5` 模式；`FolderEntry` 新增 `leftMd5` / `rightMd5` 字段；`FolderCompareResult` 新增 `elapsedMs`（`QElapsedTimer` 扫描耗时）与 `mode` 字段。
   - `formatFolderDiffReport` 导出报告升级为汇总报告格式，自动输出总计、相同数与一致率百分比、耗时，以及在 `ContentMd5` 模式下附带 `左侧MD5` / `右侧MD5` 列。
2. **四页可视化汇总 KPI 条与 MD5 展示**（`src/shell/resources/theme.qss`、`src/tools/compare/{folder,text,ini,three_way_merge}_compare_page.{h,cpp}`）
   - `theme.qss` 新增 `QFrame#summaryBar` 与语义徽章角色：`statTotal`、`statSame`（绿）、`statDiff`（红）、`statLeft`（蓝）、`statRight`（橙）、`statMd5Ok` / `statMd5Diff`（等宽 MD5 徽章）。
   - **文件夹比较页**：下拉模式新增「内容 MD5」；汇总条展示 `总计 / 相同(一致率%) / 不同 / 仅左 / 仅右 / 耗时 ms`；明细表在「内容 MD5」模式下自动展开 `左侧 MD5` 与 `右侧 MD5` 列（显示 12 位等宽前缀，悬停 Tooltip 显示完整 32 位 MD5），树形视图同步提供 MD5 Tooltip。
   - **文本比较页**：汇总条展示 `总计 N 行 / 相同(一致率%) / 修改 / 仅左 / 仅右` 及实时内容 `MD5 一致 / MD5 不同` 徽章（悬停展示完整 32 位 MD5）。
   - **INI 配置比较页**：汇总条展示 `配置节 / 总键 / 相同(一致率%) / 值不同 / 仅左 / 仅右` 及序列化内容实时 `MD5 一致 / MD5 不同` 徽章。
   - **三方合并页**：汇总条展示 `变更块 / 自动合并 / 已解决冲突 / 待解决冲突 / 输出行数`，随冲突解决与手动编辑实时联动。
3. **自动化测试补充**（`tests/ui_tests.cpp`）
   - 新增 `compare_md5AndSummaryStats`：覆盖已知 RFC 1321 MD5 向量校验、`computeFileMd5`、文件夹 `ContentMd5` 模式与报告导出校验、文本/INI 对比页实时 MD5 一致与差异校验。

### 麒麟实机验证结果（KylinSec OS 3.5 / GCC 10.3.1 / Qt 5.15.2）
- `cmake --build --preset release`：`-Wall -Wextra -Wpedantic -Werror` 零警告通过。
- `QT_QPA_PLATFORM=offscreen ctest --preset release`：`core_tests` **48/48**、`core_layering`、`ui_tests` **48/48** 全部通过。
- 实机截图视觉核验 `compare-folder-md5.png`、`compare-text.png`、`compare-ini.png`、`compare-merge.png`，所有 KPI 徽章、MD5 双列与等宽摘要均对齐清晰、无横向溢出。
- **文件夹比较补充优化**（响应 ARM64 实测反馈）：
  - 文件夹比较默认模式切换为「内容 MD5」，且无论选择哪种模式均全量计算双方 MD5、`左侧 MD5` / `右侧 MD5` 两列常显并对一致/不同做绿/红着色；
  - 新增「示例」按钮（`FolderComparePage::loadSample()`），一键在隔离数据目录生成 5 个示例文件并立即对比；
  - 汇总条与导出报告新增独立 MD5 汇总统计（`MD5一致` / `MD5不同`）。
- **双架构免源码包已刷新**（基于 commit `bacd06c`，详见 [docs/DEPLOYMENT.md](DEPLOYMENT.md)）：
  - `TengWangge-0.1.0-kylin-x86_64.tar.gz`（SHA-256: `e2115483a76550c959865b7f1cdaacfb5579c75f395d4a0e0db51cec28b5542d`）
  - `TengWangge-0.1.0-kylin-x86_64-lite.tar.gz`（SHA-256: `2f15e2f9689364730d1a461d214dd9a646fa0f438866bf689cc9d4f164e2c0a2`）
  - `TengWangge-0.1.0-kylin-aarch64.tar.gz`（SHA-256: `08b8640b1b9bc11dcfc599883e71e147bbb0f5f7d598c38240096e903e3f7e4d`）

---

## 2026-11-28 · 第七批改进（面向 20+ 工具模块的主界面可扩展导航重构）

**主题**：针对后续将持续接入 10~20+ 个业务工具的规划，重构外壳主界面导航骨架：新增 `ToolInfo::category` 业务分类、全宽「工具中心」分类卡片导航页、`Ctrl+K` 全局速搜弹窗与可横向滚动 + `»` 分类溢出菜单的弹性顶栏

### 修改前备份
- **本地 Git 备份分支**：`backup/pre-hub-dbca566`
- **本地归档**：`/Users/Apple/Desktop/work/code/gemini/backups/tengwangge_pre_hub_dbca566.{bundle,tar.gz}`
- **麒麟远程备份**：`/home/nusp/TengWangge_backups/TengWangge_gemini_pre_hub_dbca566.tar.gz`

### 主要改动
1. **工具业务分类元数据与新图标**（`src/core/tool_info.h`、`src/shell/icon_factory.cpp`）
   - `ToolInfo` 新增 `category` 字段与 `effectiveCategory()`（默认回退“通用工具”，100% 兼容旧模块）；为 `welcome`、`compare`、`task-demo`、`sysinfo` 标注业务分类。
   - `IconFactory` 新增 `hub`（3×3 宫格工具中心图标）与 `search`（放大镜速搜图标）。
2. **「工具中心」分类卡片页与 `Ctrl+K` 快速搜索**（`src/shell/tool_hub_view.{h,cpp}`、`src/shell/quick_launcher.{h,cpp}`）
   - `ToolHubView`：左侧分类统计表（`全部工具` + 各业务分类计数）+ 五圆点分割条 + 右侧实时检索框与自适应多列工具卡片网格，点击任意卡片即切换进入对应工具。
   - `QuickLauncherDialog`：`Ctrl+K` 或点击顶栏「速搜 Ctrl+K」呼出，支持按名称、编码、分类、简介实时过滤，↑↓ 选择、回车直达。
3. **弹性顶栏与导航锁联动**（`src/shell/tool_rail.{h,cpp}`、`src/shell/main_window.{h,cpp}`、`src/shell/resources/theme.qss`）
   - `ToolRail` 改为 `Expanding` 弹性宽度 + 鼠标滚轮平滑横向滚动 + 选中自动滚动入视口，彻底消除多工具撑爆窗口宽度的问题。
   - 顶栏左侧固定「工具中心」（`Ctrl+0`），工具数超过 6 个时自动显示 `»` 按分类分组溢出下拉菜单；导航锁持有期间同步禁用工具中心、`»` 菜单与 `Ctrl+K` 速搜。
4. **20 模块扩展性压力测试**（`tests/ui_tests.cpp`）
   - 新增 `window_toolHubAndQuickLauncherScaleTo20Tools`：注册 20 个工具覆盖 5 大分类，验证窗口最小宽度 ≤ 900px、分类筛选、关键字检索、快速切换与界面渲染。

### 麒麟实机验证结果（KylinSec OS 3.5 / GCC 10.3.1 / Qt 5.15.2）
- `cmake --preset release && cmake --build --preset release`：`-Wall -Wextra -Wpedantic -Werror` 零警告通过。
- `QT_QPA_PLATFORM=offscreen ctest --preset release`：`core_tests` **48/48**、`core_layering`、`ui_tests` **47/47** 全部通过。
- 实机截图核验 20 工具场景下的工具中心卡片网格、弹性顶栏 `»` 菜单与 `900×560` 最小窗口布局，无溢出无遮挡。
- **双架构免源码包已刷新**（详见 [docs/DEPLOYMENT.md](DEPLOYMENT.md)）：
  - `TengWangge-0.1.0-kylin-x86_64.tar.gz`（SHA-256: `150b86092be287facf2dce15ea28805c4a97089b7ece5f22d7d1a00a1c96958d`）
  - `TengWangge-0.1.0-kylin-x86_64-lite.tar.gz`（SHA-256: `6b28326a001188140ec9646400f12b93ea7ccb50231a150f0c38c4ac30a0d57f`）
  - `TengWangge-0.1.0-kylin-aarch64.tar.gz`（SHA-256: `e4c668fd5e456f6ddef6798f3a6dd42806b82f21f471fd3dbcfcea56a90673ab`）

---

## 2026-11-28 · 双架构免源码部署包发布与规范固化（commit `dbca566`）

**主题**：新增免源码直接部署打包方案并固化为长期发布约定——今后每次版本发布均同步产出 **麒麟 `x86_64`** 与 **麒麟 `aarch64`（ARM64）** 两套免源码部署包

### 产出与校验（基于 commit `5c7671d`）
- **x86_64 便携全量版**（23 MB）：`TengWangge-0.1.0-kylin-x86_64.tar.gz`（SHA-256: `4637a688c8254f118e73fed8fbf71a57924b3738a5e6aca34cc47ee67c744d92`）
- **x86_64 轻量版**（312 KB）：`TengWangge-0.1.0-kylin-x86_64-lite.tar.gz`（SHA-256: `23788864d81ba265ff51c7c2f2d39f6cf93c73ac662bee3d30383cac5dff7b4f`）
- **ARM64 便携全量版**（27 MB）：`TengWangge-0.1.0-kylin-aarch64.tar.gz`（SHA-256: `ab4b4ecbd90194f3a471123f6a6e685b9b1057a097f718c7d9e6bd441e292008`）

### 双架构验证结果
- **x86_64（KylinSec OS 3.5）**：在洁净目录分别通过系统 Qt5 模式与 `TENGWANGGE_USE_BUNDLED_QT=1` 兜底模式启动与渲染验证。
- **ARM64（`openEuler 22.03 LTS aarch64` / `glibc 2.34`，同源 `ky3_5.aarch64`）**：原生编译零警告，`core_tests` **48/48**、`core_layering`、`ui_tests` **46/46** 全部通过；在无 Qt5 洁净容器验证 `bin/TengWangge` 与 `plugins/platforms/libqxcb.so` 均 **0 missing libs** 并成功渲染。

### 文档更新
- 新增 [docs/DEPLOYMENT.md](DEPLOYMENT.md)：固化 `x86_64` + `aarch64` 双架构构建、洁净验证、SHA-256 校验与目标机解压即用规范。
- 更新 `README.md`：补充双架构验证环境说明与部署规范链接。

---

## 2026-11-27 · 第六批改进（commit `5c7671d`）

**主题**：围绕麒麟电力现场高频使用场景，深度增强 `compare`（文件对比）模块的编码兼容、目录浏览、批量同步、文内检索与键盘效率

### 修改前备份
- **本地 Git 备份分支**：`backup/pre-compare-enhance-e3ed62b`
- **本地归档**：`/Users/Apple/Desktop/work/code/gemini/backups/tengwangge_pre_compare_enhance_e3ed62b.{bundle,tar.gz}`
- **麒麟远程备份**：`/home/nusp/TengWangge_backups/TengWangge_gemini_pre_compare_enhance_e3ed62b.tar.gz`

### 主要改动
1. **多字符编码自动探测与原编码无损回写**（`compare_engine.{h,cpp}`、`text_compare_page.{h,cpp}`、`ini_compare_page.{h,cpp}`）
   - 新增 `TextEncoding`（`Auto` / `Utf8` / `Gb18030` / `Utf16`），支持 BOM 检测与严格 UTF-8 校验，非 UTF-8 文件自动回退 `GB18030/GBK`，彻底解决麒麟现场老配置文件中文乱码问题。
   - 文本对比页与 INI 对比页新增编码下拉框，标题栏实时标注检测编码，保存时默认按原编码回写。
2. **文件夹对比树形视图、多选批量同步、自定义忽略与拖放**（`folder_compare_page.{h,cpp}`）
   - 新增「列表 / 树形」双视图切换，树形模式按目录层级折叠并自动在父目录行汇总子项差异计数（`差异 N` / `一致`）。
   - 开启 `ExtendedSelection` 多选，支持一次性批量复制到右侧或左侧（覆盖前可选自动 `.bak` 备份）。
   - 新增可编辑的忽略规则输入框（默认 `.git;*.bak;*.o;build`，分号/逗号分隔）与本地目录/文件拖放加载。
3. **Beyond Compare 快捷键、文内查找与历史会话**
   - 文本比较页支持 `F7`/`F8` 跳上一处/下一处差异、`Alt+←/→` 当前块双向复制、`Ctrl+F` 聚焦文内查找框（左右同步定位）、`Ctrl+S` 保存。
   - 三方合并页支持 `F7`/`F8` 跳冲突、`Ctrl+S` 保存合并结果；INI 配置比较页支持多行批量同步与 `Ctrl+S` 保存。
   - 隔离目录 `<dataDir>/compare_history.json`（`0600` 权限）持久化最近 10 组对比路径，各页顶栏「历史」按钮一键回溯。
4. **自动化测试**
   - `tests/ui_tests.cpp`：新增 `compare_encodingAutoDetectAndHistory`（验证 GB18030/UTF-16 读写探测、历史去重与忽略规则解析），并扩展 `compare_folderDiffAndUiWorkflow` 覆盖树形视图、批量复制与文内查找。

### 麒麟实机验证结果（KylinSec OS 3.5 / GCC 10.3.1 / Qt 5.15.2）
- `cmake --build --preset release`：`-Wall -Wextra -Wpedantic -Werror` 零警告通过。
- `QT_QPA_PLATFORM=offscreen ctest --preset release`：`core_tests` **48/48**、`core_layering`、`ui_tests` **46/46** 全部通过。
- 实机渲染核验文件夹树形视图、文本编码/查找高亮与 INI 编码切换界面，排版清晰无横向滚动条溢出。

---

## 2026-11-27 · 第五批改进（commit `e3ed62b`）

**主题**：上线首个正式业务工具模块 `compare`（文件对比），覆盖本地文件夹递归对比、文本并排编辑对比、INI/配置文件按节键核对与 Base/Left/Right 三方合并

### 修改前备份与历史备份清理
- 已按确认删除前四批历史备份（`backup/pre-batch1..4` 及本地/麒麟归档）。
- **本批修改前备份**：
  - 本地 Git 备份分支：`backup/pre-compare-0503d6a`
  - 本地归档：`/Users/Apple/Desktop/work/code/gemini/backups/tengwangge_pre_compare_0503d6a.{bundle,tar.gz}`
  - 麒麟远程备份：`/home/nusp/TengWangge_backups/TengWangge_gemini_pre_compare_0503d6a.tar.gz`

### 主要改动
1. **纯 Qt Core 比较与合并核心引擎**（`src/tools/compare/compare_engine.{h,cpp}`）
   - **文本比较**：行级 LCS / 锚点分治比对（支持忽略空白、忽略大小写、忽略空行）+ 行内字符级差异定位 + 差异块双向复制（`applyHunkToRight` / `applyHunkToLeft`）+ Unified 报告导出 + `QSaveFile` 原子保存与自动 `.bak` 备份。
   - **三方合并**：基于 `Base / Left / Right` 的非重叠自动合并与冲突检测，支持单块/批量采纳左侧、右侧、基线、双侧保留（左+右）及冲突标记生成。
   - **INI 配置按节键比对**：面向 `sca_model_conf.ini` 等工程配置，解析并保留原文件注释与行尾注释，支持按 `[Section]` + 键名比对、双向键值同步与无损序列化回写。
   - **文件夹递归比对**：支持“大小与时间”与“内容 SHA-256”两种模式、可取消扫描、进度回调与带 `.bak` 备份的安全文件复制。
2. **四个 Beyond Compare 风格页面与模块注册**（`src/tools/compare/`）
   - `folder_compare_page.{h,cpp}`：基于 `TaskRunner` 后台工作线程与 RAII 导航锁扫描本地目录，支持过滤（全部/仅差异/仅左/仅右）、双向文件同步，**双击差异文件自动识别 `.ini/.conf/.cfg` 或普通文本并跳转到对应对比页**。
   - `text_compare_page.{h,cpp}`：带行号边栏的左右并排可编辑代码框、同步滚动、行级与字符级高亮、右侧差异概览缩略条、`仅差异` 行表切换、差异块导航/复制与 `.bak` 保存。
   - `ini_compare_page.{h,cpp}`：左侧 `[Section]` 差异统计表 + 五圆点分割条 + 右侧节键差异明细表，支持原位编辑值、选中项左右同步与导出报告。
   - `three_way_merge_page.{h,cpp}`：上方三栏（左侧 / 基线 / 右侧）源视图 + 下方冲突块列表与可直接编辑的合并输出区。
   - `src/shell/icon_factory.cpp`、`src/shell/resources/theme.qss`、`src/tools/builtin_tools.cpp`：新增 `compare / folder / merge / save / swap / copy_right / copy_left` 七枚双色矢量图标，补充 `QPushButton:checked` 选中态样式，注册 `CompareTool`（`order = 15`）。
3. **测试与文档**
   - `tests/ui_tests.cpp`：新增 `compare_textDiffInlineAndHunkCopy`、`compare_threeWayMergeAndConflictResolve`、`compare_iniSectionKeyDiffAndPreserveComments`、`compare_folderDiffAndUiWorkflow` 四组单元与全窗口 UI 测试。
   - `README.md`、`docs/ARCHITECTURE.md`、`docs/CHANGELOG.md`：同步更新模块说明与变更记录。

### 麒麟实机验证结果（KylinSec OS 3.5 / GCC 10.3.1 / Qt 5.15.2）
- `cmake --preset release && cmake --build --preset release`：`-Wall -Wextra -Wpedantic -Werror` 零警告通过。
- `QT_QPA_PLATFORM=offscreen ctest --preset release`：`core_tests` **48/48**、`core_layering`、`ui_tests` **45/45** 全部通过。
- 实机渲染核验文件夹、文本、INI、三方合并四页及顶栏新图标，排版与高亮无遮挡异常。

---

## 2026-11-27 · 第四批改进（commit `0503d6a`）

**主题**：解除旧版左侧边栏与粗糙简笔画限制，按电力自动化工程工具视觉规范全面重构顶部大图标 Ribbon 栏、高精度双色/多色矢量图标库、左树右表网格工作区与常驻极简消息框

### 修改前备份
- **本地 Git 备份分支**：`backup/pre-batch4-5d9f961`
- **本地归档**：`/Users/Apple/Desktop/work/code/gemini/backups/tengwangge_pre_batch4_5d9f961.{bundle,tar.gz}`
- **麒麟远程备份**：`/home/nusp/TengWangge_backups/TengWangge_gemini_pre_batch4_5d9f961.tar.gz`

### 主要改动
1. **统一 68px 顶部大图标横向模块栏（去除外层 204px 左侧栏与叠床架屋双顶栏）**
   - `src/shell/tool_rail.{h,cpp}`、`src/shell/main_window.{h,cpp}`：将 `ToolRail` 重构为横向 `QListView::LeftToRight` 大图标模块栏（`74×60` 单元，`30×30` 精细双色图标居上、中文标题居中居下，选中态为克制的 `#e3edf8` 浅冰蓝圆角底框与 `#b5cfea` 细描边）；顶栏右侧对称排布 `消息日志`、`操作帮助`、`退出` 大图标工具按钮；窗口标题升级为 `滕王阁@<主机名> — <模块> · <页面>`。
   - `src/shell/tool_view.{h,cpp}`：当工具仅有 1 个页面（如“本机信息”）时自动隐藏二层页签条 `#pageStrip`，多页面工具展示紧凑 `32px` 上浮白底页签条。
2. **32×32 高精度双色/多色矢量图标库与浅灰白克制配色**
   - `src/shell/icon_factory.cpp`：升级至 `32×32` 浮点坐标系重绘全套工程图标——`overview`（三枚钢蓝圆角方块 + 右上 22° 倾斜暖橙方块）、`task`（蓝橙分离扇形饼图）、`info`（三道横向参数滑轨）、`environment`（等轴测三维立方体 + 右下暖橙指针）、`status`/`scan`（深色外环 + 翠绿扫描扇区）、`exit`（钢蓝门框 + 暖橙右向箭头），以及 `16×16` 动作按钮彩色图标（橙底白箭头 `refresh`、橙底白十字 `add`、蓝框上箭头 `update`、红框垃圾桶 `delete`）。
   - `src/shell/theme.{h,cpp}`、`src/shell/resources/theme.qss`：全面切换为清爽克制的 `#f6f7f9` 浅灰顶栏/底栏 + `#ffffff` 纯白表格/树面板，去除刺眼的大面积纯色色块按钮。
3. **五圆点分割抓手与三个内置工具“左树/表 + 右侧动作栏与真实网格表格”重构**
   - `src/shell/page_chrome.{h,cpp}`：实现带五圆点抓手（纵向 `⋮` / 横向 `.....`）的 `ui::makeSplitter`、白底彩色小图标按钮 `ui::makeActionButton` 与统一网格表格初始化器 `ui::configureDataTable`。
   - `src/tools/welcome/welcome_tool.cpp`：重构为左侧 `QTreeWidget` 模块/机制分类树 + 右侧刷新/跳转动作条 + 右对齐检索框 + 6 列 `QTableWidget`；“键盘操作”页升级为支持关键字检索的标准网格表格。
   - `src/tools/sysinfo/sysinfo_tool.cpp`：单页面全幅展示左侧两列统计表（`类型名 | 数量`）+ 右侧 10 项系统/内核/Qt/DPI/隔离目录实时明细网格表格。
   - `src/tools/task_demo/task_demo_tool.{h,cpp}`：重构为左侧执行方案树 + 右侧任务控制条、紧凑进度条与 10 步阶段状态实时跟踪 `QTableWidget`。
4. **常驻极简底部消息框与实时有效时长状态栏**
   - `src/shell/log_panel.{h,cpp}`：默认展开（`~112px`）并隐藏厚重工具头，呈现纯净白底细框 `[INFO][yyyy/MM/dd HH:mm:ss] ...` 实时输出区；支持右键菜单按需呼出搜索/级别筛选栏、导出或清空。
   - `src/shell/status_strip.{h,cpp}`：底部 26px 状态栏新增每秒刷新的 `用户:<user>  启动时间:yyyy-MM-dd HH:mm:ss  有效时长:HH:mm:ss` 遥测信息。
5. **测试与文档同步更新**
   - `tests/ui_tests.cpp`：适配默认常驻消息框行为，并新增单页面自动隐藏页签条与多页面显示页签条断言。
   - `README.md`、`docs/ARCHITECTURE.md`、`docs/ADDING_A_TOOL.md`、`docs/CHANGELOG.md`：同步更新架构图、配色说明与组件脚手架文档。

### 麒麟实机验证结果（KylinSec OS 3.5 / GCC 10.3.1 / Qt 5.15.2）
- `cmake --preset release && cmake --build --preset release`：`-Wall -Wextra -Wpedantic -Werror` 零警告编译通过。
- `QT_QPA_PLATFORM=offscreen ctest --preset release`：`core_tests`、`core_layering`、`ui_tests` 全量通过，并完成多分辨率/多状态 PNG 实机渲染截图比对。

---

## 2026-11-27 · 第三批改进（commit `eff212a`）

**主题**：生产构建规范化、RPM 打包脚本、页面级激活回调与受控跨模块跳转

### 修改前备份
- **本地 Git 备份分支**：`backup/pre-batch3-90d576f`
- **本地归档**：`/Users/Apple/Desktop/work/code/gemini/backups/tengwangge_pre_batch3_90d576f.{bundle,tar.gz}`
- **麒麟远程备份**：`/home/nusp/TengWangge_backups/TengWangge_gemini_pre_batch3_90d576f.tar.gz`

### 主要改动
1. **构建与分发规范化**
   - `CMakeLists.txt`、`src/app/CMakeLists.txt`：新增 `TENGWANGGE_PREFER_SYSTEM_QT=ON`（Linux 下优先自动绑定 `/usr/lib64/cmake/Qt5` 或 `/usr/lib` 系统 Qt 5.15）、`TENGWANGGE_ENABLE_SANITIZERS=ON`（ASan + UBSan）、跨编译器警告选项，以及 `CMAKE_INSTALL_RPATH_USE_LINK_PATH OFF`（消除安装二进制中的构建机 RPATH 残留）。
   - `CMakePresets.json`：提供 `release` 与 `debug-asan` 一键构建/测试预设。
   - `packaging/tengwangge.spec`、`packaging/build_rpm.sh`：新增适配麒麟 KylinSec / openEuler 的 RPM 打包规范与一键打包脚本。
   - `packaging/github-actions-ci.yml`：提供 Release + 安装校验与 ASan/UBSan 双任务 CI 模板。
2. **生命周期与导航扩展**
   - `src/shell/i_tool.h`、`src/shell/tool_host.{h,cpp}`：新增 `ITool::pageActivated(const QString &pageId)` 回调，在工具激活或工具内切换页签时触发并兜底异常日志。
   - `src/core/platform_services.{h,cpp}`、`src/shell/main_window.cpp`：新增线程安全的 `ToolServices::requestNavigation(targetToolId, targetPageId)` 受控跳转服务，导航锁定期间自动拒绝并记入告警日志。
   - `src/tools/welcome/welcome_tool.{h,cpp}`：概览页新增“快捷进入”操作栏并重写 `pageActivated()`。
3. **测试与文档**
   - `tests/ui_tests.cpp`：新增 `host_pageActivatedFiresOnToolAndTabSwitch`、`window_requestNavigationHonoursGate`。
   - `README.md`、`docs/ADDING_A_TOOL.md`：更新预设构建、Sanitizer、RPM 打包与新钩子用法。

### 麒麟实机验证结果（KylinSec OS 3.5 / GCC 10.3.1 / Qt 5.15.2）
- `cmake --preset release && cmake --build --preset release`：自动匹配 `/usr/lib64/cmake/Qt5`，零警告通过。
- `ctest --preset release`：`core_tests` **48/48** 通过、`core_layering` 通过、`ui_tests` **41/41** 通过。
- `cmake --install` 与 `readelf -d` 核验：二进制、`.desktop`、`.svg` 图标安装完整，无残留 `RPATH/RUNPATH`，仅依赖系统原生 `libQt5*KS.so.5`。

---

## 2026-11-27 · 第二批改进（commit `90d576f`）

**主题**：业务接入准备能力增强（滚动日志落盘、日志筛选导出、隔离会话持久化、多线程任务器与通用页面组件）

### 修改前备份
- **本地 Git 备份分支**：`backup/pre-batch2-49f055a`
- **本地归档**：`/Users/Apple/Desktop/work/code/gemini/backups/tengwangge_pre_batch2_49f055a.{bundle,tar.gz}`
- **麒麟远程备份**：`/home/nusp/TengWangge_backups/TengWangge_gemini_pre_batch2_49f055a.tar.gz`

### 主要改动
1. **日志滚动落盘与面板升级**
   - `src/core/log_file_sink.{h,cpp}`、`src/core/platform_services.{h,cpp}`：新增 `LogFileSink`，自动将日志追加写入 `<root>/logs/tengwangge.log`（`0600` 权限），超限按 `.1 .. .3` 轮转。
   - `src/shell/log_panel.{h,cpp}`、`src/shell/resources/theme.qss`、`src/shell/icon_factory.cpp`：日志标题栏新增关键字实时搜索框、级别筛选下拉框（全部级别 / 警告与错误 / 仅错误）及 `[导出]` 按钮与 `exportToFile()` 接口。
2. **标准后台任务运行器与多任务锁展示**
   - `src/core/task_runner.{h,cpp}`：纯 Qt Core 实现 `TaskRunner` 与 `TaskControl`，提供独立工作线程、`QWaitCondition` 零延迟可中断休眠 `sleepMs()`、协作取消 `cancelAndWait()` / `abort()`、异常捕获与自动 RAII `NavigationLock` 管理。
   - `src/tools/task_demo/task_demo_tool.{h,cpp}`：迁移至真实多线程 `TaskRunner` 驱动。
   - `src/core/navigation_gate.{h,cpp}`、`src/shell/status_strip.{h,cpp}`、`src/shell/main_window.cpp`：新增 `NavigationGate::activeHolds()`，状态栏与关闭确认弹窗完整展示多任务并发锁定原因。
3. **隔离会话配置与通用 UI 脚手架**
   - `src/core/data_paths.{h,cpp}`、`src/core/shell_config.{h,cpp}`、`src/shell/main_window.{h,cpp}`、`src/app/main.cpp`：在 `<root>/config/shell.ini`（`0600`）持久化窗口尺寸、日志面板开关/高度与上次选中工具/页面，预留 `ToolServices::settingsFile()`。
   - `src/shell/page_chrome.{h,cpp}`：抽取 `tw::ui` 共用标签/工具条/卡片/表格行构造器，重构三个内置工具消除重复样板代码。
4. **测试与文档**
   - `tests/core_tests.cpp`、`tests/ui_tests.cpp`：新增磁盘滚动落盘与权限测试、`ShellConfig` 序列化测试、`TaskRunner` 正常/异常/秒级中断测试、日志多维筛选导出测试、跨重启会话恢复测试。

### 麒麟实机验证结果（KylinSec OS 3.5 / GCC 10.3.1 / Qt 5.15.2）
- `-DTENGWANGGE_WARNINGS_AS_ERRORS=ON` 零警告通过。
- `ctest`：`core_tests` **48/48** 通过、`core_layering` 通过、`ui_tests` **39/39** 通过。
- 实机 `stat` 核验 `<root>/logs/tengwangge.log` 权限为 `0600`；`900×560` 最小窗口下日志筛选导出栏排版完整无挤压。

---

## 2026-11-26 · 第一批改进（commit `49f055a`）

**主题**：核心/外壳底座安全与生命周期加固、对齐工业工作台设计稿的浅色 UI 重构

### 修改前备份
- **本地 Git 备份分支**：`backup/pre-batch1-7a9d11b`
- **本地归档**：`/Users/Apple/Desktop/work/code/gemini/backups/tengwangge_pre_batch1_7a9d11b.{bundle,tar.gz}`
- **麒麟远程备份**：`/home/nusp/TengWangge_backups/TengWangge_gemini_pre_batch1_7a9d11b.tar.gz`

### 主要改动
1. **核心层安全与线程加固**
   - `src/core/data_paths.{h,cpp}`：解析符号链接（`canonicalFilePath`）封堵指向系统目录的软链接绕过；无论根目录是否预建，均强制对根目录及 `tools/`、`tools/<toolId>`、`logs/` 收敛 `0700` 权限。
   - `src/core/platform_services.cpp`：`ToolServices` 的日志与状态接口支持工作线程安全调用（自动 `Qt::QueuedConnection` 投递回主线程）。
   - `src/core/status_board.{h,cpp}`：改用按 `toolId` 复用的 `QTimer`，消除高频状态更新堆积 `singleShot` 定时器。
2. **外壳生命周期与启动修复**
   - `src/shell/tool_host.{h,cpp}`：记录 `initialized` 标记，确保 `initialize()` 成功后即使 `createPages()` 失败退出时仍调用 `shutdown()`；检测并去重重复的 `QWidget*` 指针防 double-free；为 `activated/deactivated/shutdown` 异常补齐平台错误日志。
   - `src/shell/main_window.{h,cpp}`、`src/app/main.cpp`：支持构造期传入 `initialToolId`，消除 `--tool` 启动时提前实例化默认第一个工具及创建其数据目录的问题；开启 Qt 5.15 `AA_EnableHighDpiScaling` 与 `AA_UseHighDpiPixmaps`；无头平台下目录报错不再阻塞弹窗；补齐窗口图标与 `packaging/TengWangge.desktop` / `packaging/tengwangge.svg`。
3. **浅色工业工作台 UI 重构**
   - `src/shell/theme.{h,cpp}`、`src/shell/resources/theme.qss`、`src/shell/icon_factory.{h,cpp}`、`src/shell/tool_rail.{h,cpp}`、`src/shell/tool_view.{h,cpp}`、`src/shell/log_panel.cpp`、`src/shell/status_strip.{h,cpp}`：
     - 切换为浅灰外框 + 纯白表格面板 + 钢蓝选中态（`#2376b7`）+ 暖橙双色图标点缀（`#e67e22`）+ 青色/红色状态胶囊；
     - `IconFactory` 增加 `QPixmapCache` 缓存与双色绘制，修复 `ToolRailDelegate` 非像素字号与不可用工具视觉语义；
     - `ToolView` 外包无边框 `QScrollArea` 并自动同步选中页签反白图标；
     - 新增五圆点抓手分割条、框线消息日志与 `[平台]` 来源标记、状态栏用户/启动时间/版本摘要；
     - 修复 `TaskDemoPage` 进度条文字对比度问题，将内置工具页面改造为工业表格卡片风格。
4. **测试与文档**
   - `tests/core_tests.cpp`、`tests/ui_tests.cpp`：新增软链接拦截、`0700` 权限收敛、跨线程服务调用、重复控件防 double-free、`createPages` 失败后 `shutdown` 闭环、`initialToolId` 懒加载测试。

### 麒麟实机验证结果（KylinSec OS 3.5 / GCC 10.3.1 / Qt 5.15.2）
- 首次在真实麒麟 KylinSec OS 3.5 环境下零警告通过编译（链接系统原生 `libQt5*KS.so.5`，Release 产物 `444KB`）。
- `ctest`：`core_tests` **45/45** 通过、`core_layering` 通过、`ui_tests` **37/37** 通过。
- 实机核验 `--tool sysinfo` 不再误建 `tools/welcome`，目录权限全部为 `700`，所有 UI 场景截图渲染清晰无遮挡。
