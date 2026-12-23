#!/usr/bin/env bash
# 滕王阁 TengWangge v2.1.1 轻量浏览器版一键启动脚本（本地 C++17 真引擎 + Vue 3 离线 Web UI）
set -euo pipefail

APP_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BIN="${APP_DIR}/bin/TengWanggeWebServer"
[ -x "$BIN" ] || BIN="${APP_DIR}/build/src/web_server/TengWanggeWebServer"

WEB_DIR="${APP_DIR}/share/tengwangge/web"
[ -f "${WEB_DIR}/index.html" ] || WEB_DIR="${APP_DIR}/web/dist"

HOST="${TENGWANGGE_WEB_HOST:-127.0.0.1}"
PORT="${TENGWANGGE_WEB_PORT:-8088}"

# 保存宿主机原始环境，防止便携包 LD_LIBRARY_PATH 污染脚本/gdb/disql 子进程
export TENGWANGGE_ORIG_LD_LIBRARY_PATH="${LD_LIBRARY_PATH:-}"
export TENGWANGGE_ORIG_QT_PLUGIN_PATH="${QT_PLUGIN_PATH:-}"

if [ -d "${APP_DIR}/lib" ] && [ "${TENGWANGGE_USE_BUNDLED_QT:-0}" = "1" -o ! -f /usr/lib64/libQt5Core.so.5 ]; then
    export LD_LIBRARY_PATH="${APP_DIR}/lib${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}"
fi

exec "$BIN" --host "$HOST" --port "$PORT" --public-dir "$WEB_DIR" "$@"
