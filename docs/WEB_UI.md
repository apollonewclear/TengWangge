# 滕王阁 TengWangge v2.1.1 — 双前端并行 + 单一共享 C++17 后端架构

`2.1.1` 分支正式确立 **「Qt 5.15 原生桌面前端 + Vue 3 轻量 Web 前端并行开发、C++17 核心后端单一共享」** 架构：

```mermaid
flowchart TB
    subgraph Frontends["两套前端（同步并行开发）"]
        QT["Qt 5.15 原生桌面前端\n(src/shell + src/tools/*_page)\n./TengWangge.sh"]
        WEB["Vue 3 + Tailwind 离线 Web 前端\n(web/src -> web/dist, ~200 KB 零 CDN)\n./TengWanggeWeb.sh"]
    end

    subgraph Adapter["轻量协议适配层"]
        HTTP["TengWanggeWebServer\n(src/web_server: HTTP/SSE + Token 鉴权)"]
    end

    subgraph SharedBackend["单一共享 C++17 核心后端（编译一次、双端共用）"]
        ENG["tengwangge_engines\n(src/engines/CMakeLists.txt)\ncompare / deploy(6模块) / core_analyze / filter_unique / param_check"]
        CORE["tengwangge_core\n(src/core: AppInfo / DataPaths / ProcessEnv / Log)"]
    end

    subgraph Data["互通隔离数据目录 (~/.local/share/TengWangge, 0700)"]
        STORE["tools/deploy/deploy/plans.json (0600)\ntools/custom-scripts/scripts.json & history.json (0600)"]
    end

    QT --> ENG
    WEB <-->|"HTTP / SSE (127.0.0.1 + Token)"| HTTP
    HTTP --> ENG
    ENG --> CORE
    QT -. 读写互通 .-> STORE
    HTTP -. 读写互通 .-> STORE
```

## 核心设计原则
1. **后台单一事实来源（Zero Duplication）**：`src/engines/CMakeLists.txt` 定义的 `tengwangge_engines` 静态库（纯 C++17 + `Qt5::Core`，零 `Qt5::Widgets` 依赖）只编译一次，由 `TengWangge`（Qt 桌面端）与 `TengWanggeWebServer`（Web 服务端）共同链接。后续任何核心算法修复或新业务能力只需写一次，双端立即同步生效。
2. **数据目录 100% 互通**：Qt 与 Web 共用 `DataPaths::standard()`（`~/.local/share/TengWangge/`，`0700`），部署方案（`tools/deploy/`）与自定义脚本库/历史（`tools/custom-scripts/`）无缝互通。
3. **安全模型**：Web 服务默认仅绑定 `127.0.0.1`，精确校验 `Host` / `Origin`（防 DNS 重绑定与前缀绕过），启动自动生成 256-bit 随机 Session Token（支持 URL `?token=` 自动升级为 `HttpOnly; SameSite=Strict` Cookie），并发连接与 SSE 均有硬上限。

## 启动与构建

```bash
# 1. 同时编译 Qt 桌面版 + Web 服务后端 + 6/6 自动化测试
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DTENGWANGGE_WARNINGS_AS_ERRORS=ON
cmake --build build -j"$(nproc)"
QT_QPA_PLATFORM=offscreen ctest --test-dir build --output-on-failure

# 2. 启动 Qt 原生桌面版
./build/src/app/TengWangge

# 3. 启动 Vue 3 轻量 Web 版
./scripts/TengWanggeWeb.sh
# 浏览器打开终端输出的 http://127.0.0.1:8088/?token=<随机Token>
```

## 前端开发模式

```bash
cd web
npm install
npm run dev   # Vite 代理 /api -> http://127.0.0.1:8088
npm run build # 产出离线零 CDN 静态文件至 web/dist/
```
