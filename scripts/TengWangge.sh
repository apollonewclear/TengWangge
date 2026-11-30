#!/usr/bin/env bash
set -euo pipefail
APP_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# 1. 自动保留并探测中文输入法（fcitx5 / fcitx / ibus / xim），防止桌面无法切换中文输入法
if [ -z "${QT_IM_MODULE:-}" ]; then
    if pgrep -x fcitx5 >/dev/null 2>&1; then
        export QT_IM_MODULE=fcitx5
    elif pgrep -x fcitx >/dev/null 2>&1 || echo "${XMODIFIERS:-}" | grep -qi fcitx; then
        export QT_IM_MODULE=fcitx
    elif pgrep -x ibus-daemon >/dev/null 2>&1 || echo "${XMODIFIERS:-}" | grep -qi ibus; then
        export QT_IM_MODULE=ibus
    fi
fi

# 2. 按架构与系统 Qt5 存在性配置运行库与插件路径（优先使用便携包内置 Qt5 与输入法插件）
if [ -d "${APP_DIR}/lib" ]; then
    USE_BUNDLED=1
    # x86_64 麒麟桌面自带同源 libQt5WidgetsKS 时默认走系统库，支持 TENGWANGGE_USE_BUNDLED_QT=1 强制切换
    if [ "$(uname -m)" = "x86_64" ] && [ "${TENGWANGGE_USE_BUNDLED_QT:-0}" != "1" ] && [ -e /usr/lib64/libQt5WidgetsKS.so.5 ]; then
        USE_BUNDLED=0
    fi
    if [ "${USE_BUNDLED}" = "1" ]; then
        export LD_LIBRARY_PATH="${APP_DIR}/lib${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}"
        PLUGIN_PATHS="${APP_DIR}/plugins"
        for sys_plug in /usr/lib64/qt5/plugins /usr/lib64/qt5/pluginsks /usr/lib/aarch64-linux-gnu/qt5/plugins /usr/lib/x86_64-linux-gnu/qt5/plugins; do
            if [ -d "${sys_plug}" ]; then
                PLUGIN_PATHS="${PLUGIN_PATHS}:${sys_plug}"
            fi
        done
        export QT_PLUGIN_PATH="${PLUGIN_PATHS}"
        export QT_QPA_PLATFORM_PLUGIN_PATH="${APP_DIR}/plugins/platforms"
    fi
fi

exec "${APP_DIR}/bin/TengWangge" "$@"
