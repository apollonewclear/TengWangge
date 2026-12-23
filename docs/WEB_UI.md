# 滕王阁 TengWangge v2.1.1 — 轻量浏览器版（Vue 3 + 本地 C++17 真引擎）

`2.1.1` 分支在完整保留 `v2.1.0` 原生 Qt 桌面版的同时，新增了 **轻量浏览器版（Path 1）**：
- **前端（`web/`）**：Vue 3 + TypeScript + Vite + Tailwind CSS v4 + Lucide 图标，构建为 **~200 KB 零 CDN 离线静态资源（`web/dist/`）**；支持 **Obsidian Aurora 深空暗色 / Frosted Daylight 极昼浅色** 实时切换、**左右双栏分屏（`Ctrl+\`）**、**Raycast 速搜面板（`Ctrl+K`）** 与 **宿主机文件/目录可视化选择器**。
- **后端（`src/web_server/`）**：`TengWanggeWebServer` 直接链接 `tengwangge_engines`（无 GUI 依赖的真实 C++17 核心库），零重写复用全部 8 大模块的生产级引擎（文件/INI/三方合并/目录对比、平台部署、进程组隔离脚本执行、`gdb` 崩溃剖析、目录树筛选去重、JSON/XML/INI 参数结构树与实时 `/proc` SSE 遥测）。

## 安全模型
1. 默认仅绑定 `127.0.0.1`，并通过精确 `QUrl::StrictMode` 校验 `Host` 与 `Origin`（杜绝 DNS 重绑定与前缀绕过）。
2. 启动自动生成 256-bit 随机 Session Token，打开启动链接（`http://127.0.0.1:8088/?token=...`）自动写入 `HttpOnly; SameSite=Strict` Cookie，未授权访问 `/api/*` 均返回 `401`。
3. 并发连接数与 SSE 连接数均有硬上限，静态资源经 `canonicalFilePath` 防路径穿越与软链逃逸，响应头强制附带零 CDN CSP。

## 快速启动

```bash
# 1. 解压免源码轻量 Web 部署包后直接运行
./TengWanggeWeb.sh

# 2. 在浏览器中打开终端输出的带 ?token= 链接（默认 http://127.0.0.1:8088/?token=...）
```

## 前端开发模式

```bash
cd web
npm install
npm run dev   # Vite 代理 /api -> http://127.0.0.1:8088
npm run build # 产出离线零 CDN 静态文件至 web/dist/
```
