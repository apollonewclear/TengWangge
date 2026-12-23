# 变更记录（Changelog）

本文件记录滕王阁（TengWangge）当前正式版本的架构特性、麒麟实机验证结果与双架构免源码部署包校验和。

---

## 2026-12-23 · 正式发布 `tengwangge_v2.1.0`（`main` 主干 · 8 大核心模块精简正式版）

**主题**：聚焦生产运维核心链路，以 **8 大核心内置模块**（概览、文件对比、平台部署、自定义脚本、崩溃分析、筛选去重、参数检查、本机信息）构建轻量化、零网络依赖的麒麟桌面运维工具箱平台 `v2.1.0`（Git Tag `tengwangge_v2.1.0`）

### 核心特性与技术规格
1. **现代桌面外壳与双主题引擎**（`src/shell/`）
   - 默认提供 **Obsidian Aurora（深空黑曜石极光）** 与 **Frosted Daylight（极昼科技）** 双套主题，支持无残留实时切换；
   - 顶部 `2px` 极光能量灯带、可拖拽左右双栏分屏工作区（`Ctrl+\`）、单工具非阻塞运行态徽章、`Ctrl+K` 悬浮命令面板与跨工具 Intent 总线（`PlatformServices::dispatchIntent`）；
   - 首页 `AuroraHeroBanner` 紧凑运维态势中枢，集成 4 枚核心工具直达入口、3 联真实 `/proc` 实时算力/内存/磁盘面积波形卡片与 7 模块 Bento 矩阵。
2. **8 大核心内置工具模块**（`src/tools/`）
   - **文件对比（`compare`）**：文本并排对比、目录树差异、INI 语义对比与三方合并；
   - **平台部署（`deploy`）**：模块化 6 引擎架构（`deploy_shell_fs` / `deploy_sql_ops` / `deploy_config_ops` / `deploy_plan_io` / `deploy_verify` / `deploy_engine`），支持多级编排、全格式配置修改（含按节作用域 `replace_keys`）、达梦/金仓 SQL、提权哨兵防二次执行、`.tar`/`.zip` 软链逃逸拦截与事务级回退；
   - **自定义脚本（`custom-scripts`）**：集成 `QSourceHighliter` 多语言零正则语法高亮引擎、Unix 进程组（`setpgid`）整树回收、流式输出与 `history.json`（`0600`）持久化；
   - **崩溃分析（`core-analyze-high`）**、**筛选去重（`filter-unique-high`）**、**参数检查（`param-check-high`）**、**本机信息（`sysinfo`）** 与 **概览（`welcome`）**。
3. **零冗余依赖与双架构瘦身验证**
   - 仅保留核心 `Qt5`（`Core`/`Gui`/`Widgets` 及可选 `Svg`）与 `QSourceHighliter`（MIT），彻底不含 `Qt5::Network`、`QML`/`Quick`/`VirtualKeyboard`/`Wayland`/`KF5` 及非核心演示模块；
   - 麒麟 KylinSec OS 3.5 `x86_64` 实机 `-Werror` 零警告编译通过，**6/6 CTest 100% 通过**；openEuler 22.03 `ARM64` 无 Qt5 洁净验证 `0 missing libs` 通过，双架构均内置 `fcitx-qt5` 中文输入法插件。

### `v2.1.0`（`tengwangge_v2.1.0`）双架构免源码部署包（全量 6/6 CTest + `fcitx-qt5` + SHA-256 校验通过）
- `TengWangge-2.1.0-kylin-x86_64.tar.gz`（`28 MB`，SHA-256: `b25cda443ddff41dc0b5f2c9cd8b5ef7de42211dd4153690cfc7db821f498fc0`）
- `TengWangge-2.1.0-kylin-x86_64-lite.tar.gz`（`1.2 MB`，SHA-256: `d710aa4a3340b946a30477e56b5a9a0e603b7fcdfb79f24ebd5ae78afdab3a2b`）
- `TengWangge-2.1.0-kylin-aarch64.tar.gz`（`27 MB`，SHA-256: `3b000b2e19967b8858d9f86cc3acee903ca0a0a6bf4547c50ac7539ed9d2dd7c`）
