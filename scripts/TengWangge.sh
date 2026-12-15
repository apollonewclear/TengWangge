#!/usr/bin/env bash
set -euo pipefail
APP_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# 1. 自动保留并探测中文输入法（fcitx5 / fcitx / ibus），便携包已内置同源 Qt5 输入法插件
if [ -z "${QT_IM_MODULE:-}" ] || [ "${QT_IM_MODULE:-}" = "xim" ]; then
    if pgrep -x fcitx5 >/dev/null 2>&1 || pgrep -f "/fcitx5" >/dev/null 2>&1; then
        export QT_IM_MODULE=fcitx5
    elif pgrep -x fcitx >/dev/null 2>&1 || pgrep -f "/fcitx" >/dev/null 2>&1 || echo "${XMODIFIERS:-}" | grep -qi fcitx; then
        export QT_IM_MODULE=fcitx
    elif pgrep -x ibus-daemon >/dev/null 2>&1 || echo "${XMODIFIERS:-}" | grep -qi ibus; then
        export QT_IM_MODULE=ibus
    fi
fi

# 2. 按架构与系统 Qt5 存在性配置运行库与插件路径
#    注意：使用内置 Qt5 时必须配合 bin/qt.conf 严格隔离插件与平台主题，
#    绝不可混入宿主机 /usr/lib64/qt5/plugins 或 pluginsks（不同 ABI 的 libQt5Core/CoreKS 混载会导致 QThread/no screens 崩溃）。
if [ -d "${APP_DIR}/lib" ]; then
    USE_BUNDLED=1
    if [ "$(uname -m)" = "x86_64" ] && [ "${TENGWANGGE_USE_BUNDLED_QT:-0}" != "1" ] \
       && [ -e /usr/lib64/libQt5WidgetsKS.so.5 ] && [ -e /usr/lib64/libQt5NetworkKS.so.5 ] \
       && ! ldd "${APP_DIR}/bin/TengWangge" 2>/dev/null | grep -q "not found"; then
        USE_BUNDLED=0
    fi
    if [ "${USE_BUNDLED}" = "1" ]; then
        export TENGWANGGE_BUNDLED_APP_DIR="${APP_DIR}"
        export TENGWANGGE_ORIG_LD_LIBRARY_PATH="${LD_LIBRARY_PATH:-}"
        export TENGWANGGE_ORIG_QT_PLUGIN_PATH="${QT_PLUGIN_PATH:-}"
        export TENGWANGGE_ORIG_QT_QPA_PLATFORM_PLUGIN_PATH="${QT_QPA_PLATFORM_PLUGIN_PATH:-}"
        unset QT_QPA_PLATFORMTHEME QT_STYLE_OVERRIDE QT_QPA_GENERIC_PLUGINS QT_PLUGIN_PATH QT_QPA_PLATFORM_PLUGIN_PATH
        export LD_LIBRARY_PATH="${APP_DIR}/lib${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}"
        export QT_PLUGIN_PATH="${APP_DIR}/plugins"
        export QT_QPA_PLATFORM_PLUGIN_PATH="${APP_DIR}/plugins/platforms"
        if [ -z "${QT_QPA_PLATFORM:-}" ] && [ -n "${DISPLAY:-}" ]; then
            export QT_QPA_PLATFORM=xcb
        fi
    fi
fi

exec "${APP_DIR}/bin/TengWangge" "$@"
