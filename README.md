# 滕王阁 TengWangge

面向麒麟桌面的 AI 次世代可扩展工具箱平台（`v2.0.0` 正式版 · Git Tag `tengwangge_v2.0.0`，上一代经典稳定版见标签 `tengwangge_v1.1.2`）：采用 **深空黑曜石极光（Obsidian Aurora AI）/ 极昼科技（Frosted Daylight AI）双主题 + 顶部 2px 极光霓虹灯带 + AI 极光态势中枢（动态双正弦极光波、三联实时算力面积波形 Bento 卡片、发光模块矩阵）+ 双引擎 AI 智能运维副驾侧边栏（`Ctrl+J`，支持离线内置麒麟专家引擎与在线 Ollama/DeepSeek/Qwen SSE 流式接入）**，并原生融合三大外部开源组件（**`MD4C` CommonMark/GFM 高速 Markdown 引擎**、**`QSourceHighliter` 多语言零正则语法高亮引擎**、**`QtWaitingSpinner` 矢量微加载动画**）及 `Qt5::Network` / `Qt5::Svg`。

当前已内置 **10 个核心模块**：
1. **概览（`welcome`）**：AI 态势中枢（Bento Mission Control：动态极光横幅 + 自然语言指令栏 + 实时 CPU/内存/磁盘波形卡 + 发光模块矩阵）、全模块配置总览与 12 项快捷键速查；
2. **功能导览（`showcase`）**：7 大章节预生成中文语音解说 + 麒麟实机截图导览 + 一键直达对应工具，同时提供独立离线 HTML5 交互语音演示页（`resources/showcase/index.html`）；
3. **文件对比（`compare`）**：参考 Beyond Compare，提供**文本并排对比（虚拟占位行 1:1 严格对齐滚动、中央缩略条视口滑块、当前行同步高亮、底部双行字符级细节对比栏、单块复制与多编码自动识别）**、**三方合并与冲突裁决**、**INI 配置按节/键语义对比（保留注释）** 及 **目录递归与 MD5 核验**；
4. **平台部署（`deploy`）**：面向国产麒麟现场的可配置化部署工作台，包含：
   - **多级树形流程编排**：大流程 / 嵌套子组 / 子步骤（解压压缩包、拷贝目录、拷贝文件、原子迁移目录、新建目录、配置文件修改、数据库脚本执行），支持压缩包免解压树形浏览、`${EXTRACT_DIR}` 与方案级 `${VAR}` 共享环境变量；
   - **全格式配置文件修改**：支持 INI/CONF（紧密 `key=value`）、Key=Value、`/etc/hosts`（`IP<TAB>主机名`）、任意深层多层级 XML（路径条件 `[id="x"]` / 下标 `[2]` / `@属性` / 注释）、**批量模板生成（A 列清单 + 自增序号展开、已有序号清空/顺延、`[{ITEM}]` 置顶、`[anchor]` 前清空旧配置插入，以及 `mode=replace_keys` 原位替换已有同名键行）**、特权用户（`root` / `dmdba`）原位覆写保属主权限（内置 `su` 认证哨兵防 `sudo` 二次误执行）、多编码自动保编码读写、并排 Diff 预览，以及 **全方案「配置总表」与总 CSV 一键导入/导出/模板**；
   - **数据库脚本批量执行**：深度适配达梦 DM8（`disql`）、人大金仓（`ksql`）、Shell+`disql` 包装脚本、SQLite3 与自定义 CLI 模板（密码经 `$DB_PASSWORD` 环境变量透传与日志脱敏，不暴露在 `/bin/sh -c` 进程参数中），支持自然版本号排序、高危 SQL 风险扫描、执行后 SQL 断言校验与配对回退脚本；
   - **执行监控、精准回退与全量校验**：执行前静态预检（含 `.tar`/`.zip` 越界符号链接逃逸对称拦截）、可视化流程图进度与日志流、覆盖前自动无损备份、按步/全量事务级回退（含特权文件原位恢复），以及全量 MD5、配置落盘值与跨文件共享变量一致性校验；
5. **自定义脚本（`custom-scripts`）**：免重编译手动新增、JSON 清单批量导入、切行/退出自动保存并异步执行任意 Shell / Python 脚本，内置 `QSourceHighliter` 语法高亮与行号栏、Unix 进程组整树终止、自定义环境变量、最近 30 条执行历史持久化（`history.json`）、一键分屏对比输出与报错一键「✦ AI 诊断」闭环（支持一键示例与回退）；
6. **崩溃分析（`core-analyze-high`）**：四窗格可拖拽 Linux `core` 崩溃转储分析工具，调用系统命令解读崩溃信号、程序二进制、线程栈与排障结论（内置语义状态胶囊、一键示例/回退与一键分屏对比报告）；
7. **筛选去重（`filter-unique-high`）**：多窗格工作台，按关键字列表扫描目录树、过滤命中/排除文件并二次确认安全去重（内置语义状态胶囊、支持一键示例与回退）；
8. **参数检查（`param-check-high`）**：四窗格可视化树形编辑器，支持 JSON / XML / INI 结构校验、检索与安全保存（支持一键示例与回退）；
9. **任务演示（`task-demo`）**：异步任务调度、进度回传、取消与单工具运行态锁示例；
10. **本机信息（`sysinfo`）**：顶部纯 `QPainter` 270° 实时环形硬件仪表盘（CPU / 物理内存 / 根目录磁盘）及操作系统、内核架构、网络环境巡检。

- 仅桌面端；Qt 5.15、C++17、CMake；不使用 Qt 6 专有 API
- 核心库（`src/core`）只依赖 Qt Core，与 Widgets 外壳分离
- 界面为简体中文；内建 `fcitx-qt5` 中文输入法支持；密码仅存内存会话态，绝不落盘写入配置或日志
- 数据目录是产品自己的隔离路径，不依赖本机上任何其他产品的路径

文档：[架构说明](docs/ARCHITECTURE.md) · [如何新增一个工具](docs/ADDING_A_TOOL.md) · [双架构部署规范（x86_64 + ARM64）](docs/DEPLOYMENT.md) · [变更记录](docs/CHANGELOG.md)

## 目录

```
CMakeLists.txt
cmake/                      ctest 用的分层检查脚本
packaging/                  TengWangge.desktop、RPM 构建脚本与 CI 模板（github-actions-ci.yml）
resources/showcase/         7 大章节中文语音配音（.wav）、实机截图与独立离线 HTML5 演示页
scripts/                    启动脚本 TengWangge.sh、qt.conf 与双架构一键打包脚本（build_x86_64_bundle.sh / build_arm64_bundle.sh）
third_party/                外部 MIT 开源组件静态库（md4c / qsourcehighliter / qtwaitingspinner）
src/core/                   平台语义（Qt Core）：日志、状态、导航锁、数据目录、子进程环境隔离、任务调度、服务句柄
src/shell/                  Widgets/Network 外壳：ITool、注册表、ToolHost、MainWindow、ToolRail、AiCopilotPanel、MarkdownRenderer、Theme + QSS
src/tools/                  内置工具（welcome / showcase / compare / deploy[6 子模块引擎] / custom_scripts / core_analyze_high / filter_unique_high / param_check_high / task_demo / sysinfo）+ builtin_tools.cpp
src/app/                    可执行文件 TengWangge
tests/                      core_tests、core_layering、ui_tests（offscreen）
docs/                       架构、扩展指南、双架构部署规范与全量变更记录
THIRD_PARTY_NOTICES.md      外部开源组件（MIT）版权与许可声明
```

## 环境要求

| 组件 | 要求 | 说明 |
| --- | --- | --- |
| 编译器 | GCC 10 或更新（也用 Clang 验证过），支持 C++17 | 麒麟 KylinSec 3.5 自带 GCC 10 |
| CMake | ≥ 3.16（按 3.22 验证） | |
| Qt | 5.15（Core、Widgets、Network、Test，可选 Svg） | 不支持 Qt 6 |
| 字体 | 任意中文字体；推荐 Noto Sans CJK SC / 思源黑体 | 主题按 Noto Sans CJK SC → 思源黑体 → 文泉驿微米黑 → 微软雅黑 → sans-serif 回退 |

安装依赖（包名因发行版而异，下面是常见写法，请按本机包管理器确认）：

```bash
# RPM 系（麒麟 KylinSec / openEuler 系）
sudo dnf install gcc-c++ cmake make qt5-qtbase-devel

# Debian / Ubuntu / 优麒麟
sudo apt install build-essential cmake qtbase5-dev
```

`qt5-qtbase-devel` / `qtbase5-dev` 已包含 Core、Gui、Widgets、Network 和 Test 的头文件与库（如需可选 SVG 渲染扩展，可额外安装 `qt5-qtsvg-devel` / `libqt5svg5-dev`）。

## 编译

```bash
cmake -S . -B build
cmake --build build -j"$(nproc)"
```

可选项：

| 选项 | 默认 | 作用 |
| --- | --- | --- |
| `-DCMAKE_BUILD_TYPE=Debug` | Release | 默认 Release |
| `-DTENGWANGGE_BUILD_TESTS=OFF` | ON | 不编译测试（不需要 Qt Test） |
| `-DTENGWANGGE_WARNINGS_AS_ERRORS=ON` | OFF | 把 `-Wall -Wextra -Wpedantic` 的警告当作错误 |
| `-DTENGWANGGE_ENABLE_SANITIZERS=ON` | OFF | 开启 AddressSanitizer 与 UndefinedBehaviorSanitizer |
| `-DTENGWANGGE_PREFER_SYSTEM_QT=ON` | ON | Linux 下优先链接系统 `/usr/lib64` 或 `/usr/lib` 的 Qt 5.15 |

也支持 CMake Presets（CMake ≥ 3.21）：

```bash
cmake --preset release && cmake --build --preset release -j"$(nproc)" && ctest --preset release
```

在麒麟 KylinSec / openEuler 上构建 RPM 安装包（需安装 `rpm-build`）：

```bash
./packaging/build_rpm.sh
```

Qt 不在默认路径时：`cmake -S . -B build -DCMAKE_PREFIX_PATH=/path/to/Qt5.15`。

## 运行

```bash
./build/src/app/TengWangge
```

首次运行会在 `~/.local/share/TengWangge/` 下创建数据目录（权限 0700）。想换位置，或在测试、
受控环境里隔离数据：

```bash
TENGWANGGE_DATA_DIR=/tmp/tengwangge-data ./build/src/app/TengWangge
```

根目录不允许是空、`/` 或系统目录（`/etc`、`/usr` 等）；不合规会直接报错退出，不会回退到别处。

命令行：

| 参数 | 说明 |
| --- | --- |
| `--version` | 打印版本 |
| `--tool <id>` | 启动后选中某个工具，如 `task-demo` |
| `--page <id>` | 启动后选中当前工具的某一页 |
| `--show-log` | 启动时展开日志面板 |
| `--window-size 宽x高` | 窗口大小，例如 `1280x800` |
| `--screenshot <文件>` | 渲染后保存 PNG 并退出，可配合 `QT_QPA_PLATFORM=offscreen` 在无显示环境下出图 |

安装（可选）：`cmake --install build --prefix ~/.local` 会安装可执行文件和 `.desktop` 文件，
不会写任何系统目录（前提是 prefix 不指向系统目录）。

### 键盘操作

| 键 | 作用 |
| --- | --- |
| `Ctrl+0` | 打开「工具中心」分类卡片网格页 |
| `Ctrl+B` | 展开 / 折叠左侧工具导航栏（`188px ↔ 52px` 平滑动画） |
| `Ctrl+J` | 开启 / 收起右侧 AI 智能运维副驾侧边栏（自然语言脚本生成 + 一键注入） |
| `Ctrl+\` | 开启 / 关闭左右双栏分屏对照工作区 |
| `Ctrl+Shift+T` | 实时切换 Obsidian Aurora AI 深空暗色 / Frosted Daylight AI 极昼浅色主题 |
| `Ctrl+K` | 打开 Raycast 风格悬浮命令面板，按名称/拼音直达工具或执行全局动作 |
| `Ctrl+1 … Ctrl+9` | 切换到第 N 个工具 |
| `Alt+↑ / Alt+↓` | 上一个 / 下一个工具 |
| `Ctrl+PageUp / PageDown` | 当前工具的上一页 / 下一页 |
| `F6` | 在工具栏、页面条、页面、日志之间移动焦点 |
| `Ctrl+L` | 显示 / 隐藏日志面板 |
| `F1` | 键盘帮助 |

单个工具执行后台长任务期间采用**非阻塞单工具运行态保护**：仅锁定运行中工具自身的页内切换并禁止关闭其标签，在左侧栏与顶部标签显示琥珀色运行中徽章（`●`），您仍可自由切换到其他空闲工具或分屏对照。

## 测试

```bash
cd build
QT_QPA_PLATFORM=offscreen ctest --output-on-failure
```

| 测试 | 说明 |
| --- | --- |
| `core_tests` | 核心库单元测试，只用 `QCoreApplication` |
| `core_layering` | 检查 `src/core` 没有引入 Widgets / Gui |
| `ui_tests` | offscreen UI 测试：注册表、生命周期、两层导航、导航锁、状态栏、日志、键盘、主题、文件对比、平台部署等 |
| `core_analyze_high_tests` | Core 崩溃转储文件分析工具专项单测 |
| `filter_unique_high_tests` | 关键字文件过滤去重工具专项单测 |
| `param_check_high_tests` | JSON/XML/INI 参数检查与树形编辑器专项单测 |

`ui_tests` 需要 Qt 的 `offscreen` 平台插件（Qt 5.15 默认带），无需 X11/Wayland 显示。
想看关键状态的截图：

```bash
mkdir -p /tmp/tw-shots
TENGWANGGE_SCREENSHOT_DIR=/tmp/tw-shots QT_QPA_PLATFORM=offscreen ./build/tests/tengwangge_ui_tests
```

## 验证状态

本仓库在下列环境验证过（全部 `-DTENGWANGGE_WARNINGS_AS_ERRORS=ON`，三类测试全部通过；每次发版均同步产出 `x86_64` 与 `aarch64` 两套免源码部署包，详见 [docs/DEPLOYMENT.md](docs/DEPLOYMENT.md)）：
- **麒麟 KylinSec OS 3.5（x86_64）**（内核 `4.19.90-2408.1.0.0288.kb30.ky3_5.x86_64`，GCC 10.3.1，CMake 3.22.0，Qt 5.15.2）
- **麒麟 KylinSec OS 3.5 / openEuler 22.03 LTS（ARM64 / aarch64）**（`glibc 2.34`，GCC 10.3.1，CMake 3.22.0，Qt 5.15.2）
- Ubuntu 24.04 + Qt 5.15.13（g++ 10、g++ 13、clang++ 18；CMake 3.22.6 与 3.28）

## 许可与素材

界面图标全部由内置零依赖 SVG 矢量引擎与 `QPainter` 代码绘制，没有引入第三方商业图片或素材。引入的 3 个 MIT 协议外部开源组件（`MD4C`、`QSourceHighliter`、`QtWaitingSpinner`）的版权与许可文本见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。
