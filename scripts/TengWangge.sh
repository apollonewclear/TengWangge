#!/usr/bin/env bash
set -euo pipefail
APP_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# 1. 自动保留并探测中文输入法（fcitx5 / fcitx / ibus），便携包已内置同源 Qt5 输入法插件
if [ -z "${QT_IM_MODULE:-}" ]; then
    if pgrep -x fcitx5 >/dev/null 2>&1; then
        export QT_IM_MODULE=fcitx5
    elif pgrep -x fcitx >/dev/null 2>&1 || echo "${XMODIFIERS:-}" | grep -qi fcitx; then
        export QT_IM_MODULE=fcitx
    elif pgrep -x ibus-daemon >/dev/null 2>&1 || echo "${XMODIFIERS:-}" | grep -qi ibus; then
        export QT_IM_MODULE=ibus
    fi
fi

# 2. 按架构与系统 Qt5 存在性配置运行库与插件路径
#    注意：使用内置 Qt5 时必须严格隔离 QT_PLUGIN_PATH="${APP_DIR}/plugins"，
#    绝不可混入宿主机 /usr/lib64/qt5/pluginsks（不同 ABI 的 libQt5CoreKS 混载会导致 QThread/no screens 崩溃）。
if [ -d "${APP_DIR}/lib" ]; then
    USE_BUNDLED=1
    if [ "$(uname -m)" = "x86_64" ] && [ "${TENGWANGGE_USE_BUNDLED_QT:-0}" != "1" ] && [ -e /usr/lib64/libQt5WidgetsKS.so.5 ]; then
        USE_BUNDLED=0
    fi
    if [ "${USE_BUNDLED}" = "1" ]; then
        export LD_LIBRARY_PATH="${APP_DIR}/lib${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}"
        export QT_PLUGIN_PATH="${APP_DIR}/plugins"
        export QT_QPA_PLATFORM_PLUGIN_PATH="${APP_DIR}/plugins/platforms"
    fi
fi

exec "${APP_DIR}/bin/TengWangge" "$@"
