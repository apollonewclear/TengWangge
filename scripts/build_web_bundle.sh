#!/usr/bin/env bash
# 打包滕王阁 TengWangge v2.1.1 轻量浏览器版（本地 C++17 真引擎 + Vue 3 离线 Web UI，支持 x86_64 与 aarch64）
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT_DIR="${1:-${ROOT_DIR}/out}"
VERSION="${VERSION:-2.1.1}"
ARCH="$(uname -m)"
BUILD_DIR="${BUILD_DIR:-${ROOT_DIR}/build_web_${ARCH}}"

mkdir -p "${OUT_DIR}"

if [ ! -f "${ROOT_DIR}/web/dist/index.html" ]; then
    echo "错误：未找到 ${ROOT_DIR}/web/dist/index.html，请先在 web/ 目录执行 npm run build" >&2
    exit 1
fi

cmake -S "${ROOT_DIR}" -B "${BUILD_DIR}" \
    -DCMAKE_BUILD_TYPE=Release \
    -DTENGWANGGE_WARNINGS_AS_ERRORS=ON \
    -DTENGWANGGE_BUILD_TESTS=OFF \
    -DTENGWANGGE_BUILD_WEB_SERVER=ON
cmake --build "${BUILD_DIR}" --target TengWanggeWebServer -j"$(nproc)"

STAGE_NAME="TengWangge-${VERSION}-web-kylin-${ARCH}"
STAGE="/tmp/${STAGE_NAME}"
rm -rf "${STAGE}"
mkdir -p "${STAGE}/bin" "${STAGE}/lib" "${STAGE}/share/tengwangge/web"

cp "${BUILD_DIR}/src/web_server/TengWanggeWebServer" "${STAGE}/bin/"
strip --strip-unneeded "${STAGE}/bin/TengWanggeWebServer" || true
cp -a "${ROOT_DIR}/web/dist/." "${STAGE}/share/tengwangge/web/"
cp "${ROOT_DIR}/scripts/TengWanggeWeb.sh" "${STAGE}/TengWanggeWeb.sh"
chmod +x "${STAGE}/bin/TengWanggeWebServer" "${STAGE}/TengWanggeWeb.sh"

# 收集仅 Qt5Core 与非系统依赖库（零 Widgets/Gui/Network/WebEngine）
ldd "${STAGE}/bin/TengWanggeWebServer" 2>/dev/null | awk '/=> \//{print $3}' | while read -r lib; do
    base="$(basename "$lib")"
    case "$base" in
        libc.so*|libm.so*|libdl.so*|librt.so*|libpthread.so*|libresolv.so*|ld-linux*|libstdc++.so*|libgcc_s.so*)
            continue ;;
    esac
    if [ -f "$lib" ] && [ ! -e "${STAGE}/lib/${base}" ]; then
        cp -L "$lib" "${STAGE}/lib/${base}"
    fi
done

MISSING="$(LD_LIBRARY_PATH="${STAGE}/lib" ldd "${STAGE}/bin/TengWanggeWebServer" | grep 'not found' || true)"
if [ -n "${MISSING}" ]; then
    echo "MISSING LIBS: ${MISSING}" >&2
    exit 1
fi

(cd /tmp && tar -czf "${OUT_DIR}/${STAGE_NAME}.tar.gz" "${STAGE_NAME}")
(cd "${OUT_DIR}" && sha256sum "${STAGE_NAME}.tar.gz" > "${STAGE_NAME}.tar.gz.sha256")
ls -lh "${OUT_DIR}/${STAGE_NAME}.tar.gz"
cat "${OUT_DIR}/${STAGE_NAME}.tar.gz.sha256"
