#!/usr/bin/env bash
# 在麒麟 KylinSec OS 3.5 / Linux x86_64 宿主机上一键构建全量自包含包与轻量升级包（零源码）。
# 用法：bash scripts/build_x86_64_bundle.sh [输出目录]
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SRC_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"
OUT_DIR="${1:-${SRC_DIR}/dist}"
VERSION="$(sed -n 's/^project(TengWangge VERSION \([^ ]*\).*/\1/p' "${SRC_DIR}/CMakeLists.txt" | head -n 1)"
VERSION="${VERSION:-2.0.0}"

BUILD_DIR="${SRC_DIR}/build_x86_64_release"
mkdir -p "${OUT_DIR}"

cmake -S "${SRC_DIR}" -B "${BUILD_DIR}" \
  -DCMAKE_BUILD_TYPE=Release \
  -DTENGWANGGE_WARNINGS_AS_ERRORS=ON \
  -DTENGWANGGE_BUILD_TESTS=ON
cmake --build "${BUILD_DIR}" -j"$(nproc)"
QT_QPA_PLATFORM=offscreen ctest --test-dir "${BUILD_DIR}" --output-on-failure

STAGE_ROOT="/tmp/tw_x86_64_stage_$$"
FULL_NAME="TengWangge-${VERSION}-kylin-x86_64"
LITE_NAME="TengWangge-${VERSION}-kylin-x86_64-lite"
FULL_DIR="${STAGE_ROOT}/${FULL_NAME}"
LITE_DIR="${STAGE_ROOT}/${LITE_NAME}"
trap 'rm -rf "${STAGE_ROOT}"' EXIT

mkdir -p "${FULL_DIR}/bin" "${FULL_DIR}/lib" \
  "${FULL_DIR}/plugins/platforms" \
  "${FULL_DIR}/plugins/imageformats" \
  "${FULL_DIR}/plugins/iconengines" \
  "${FULL_DIR}/plugins/xcbglintegrations" \
  "${FULL_DIR}/plugins/platforminputcontexts" \
  "${FULL_DIR}/share" \
  "${FULL_DIR}/doc"

cp "${BUILD_DIR}/src/app/TengWangge" "${FULL_DIR}/bin/TengWangge"
strip --strip-unneeded "${FULL_DIR}/bin/TengWangge" || true
cp "${SRC_DIR}/scripts/TengWangge.sh" "${FULL_DIR}/TengWangge.sh"
cp "${SRC_DIR}/scripts/qt.conf" "${FULL_DIR}/bin/qt.conf"
chmod +x "${FULL_DIR}/bin/TengWangge" "${FULL_DIR}/TengWangge.sh"
cp "${SRC_DIR}/docs/DEPLOYMENT.md" "${FULL_DIR}/doc/DEPLOYMENT.md" 2>/dev/null || true
if [ -d "${SRC_DIR}/resources/showcase" ]; then
  cp -a "${SRC_DIR}/resources/showcase" "${FULL_DIR}/share/"
fi

QT_PLUGINS="$(qmake-qt5 -query QT_INSTALL_PLUGINS 2>/dev/null || echo /usr/lib64/qt5/plugins)"
copy_plugin() {
  local sub="$1" name="$2"
  [ -f "${QT_PLUGINS}/${sub}/${name}" ] && cp -a "${QT_PLUGINS}/${sub}/${name}" "${FULL_DIR}/plugins/${sub}/" || true
}
# 仅按需白名单拷贝实际使用的 Qt5 插件，避免误带 libqtvirtualkeyboard/wayland 拖入十余 MB 无用 QML/Quick 依赖
for p in libqxcb.so libqoffscreen.so libqminimal.so; do copy_plugin platforms "$p"; done
for p in libfcitxplatforminputcontextplugin.so libfcitx5platforminputcontextplugin.so libibusplatforminputcontextplugin.so libcomposeplatforminputcontextplugin.so; do copy_plugin platforminputcontexts "$p"; done
for p in libqsvg.so libqjpeg.so libqgif.so libqico.so; do copy_plugin imageformats "$p"; done
for p in libqsvgicon.so; do copy_plugin iconengines "$p"; done
for p in libqxcb-glx-integration.so; do copy_plugin xcbglintegrations "$p"; done

# 强制校验 fcitx 中文输入法插件必须存在
if [ ! -f "${FULL_DIR}/plugins/platforminputcontexts/libfcitxplatforminputcontextplugin.so" ]; then
  echo "ERROR: libfcitxplatforminputcontextplugin.so not found in ${QT_PLUGINS}/platforminputcontexts" >&2
  exit 1
fi

collect_deps() {
  ldd "$1" 2>/dev/null | awk '/=> \//{print $3}' | while read -r lib; do
    base="$(basename "${lib}")"
    case "${base}" in
      libc.so*|libm.so*|libdl.so*|librt.so*|libpthread.so*|libresolv.so*|ld-linux*|libstdc++.so*|libgcc_s.so*|libGL*.so*|libEGL*.so*|libdrm*.so*|libX11*.so*|libxcb.so*)
        continue ;;
    esac
    if [ -f "${lib}" ] && [ ! -e "${FULL_DIR}/lib/${base}" ]; then
      cp -L "${lib}" "${FULL_DIR}/lib/${base}"
    fi
  done
}

collect_deps "${FULL_DIR}/bin/TengWangge"
for p in "${FULL_DIR}"/plugins/*/*.so; do
  [ -f "${p}" ] && collect_deps "${p}"
done
for pass in 1 2; do
  for l in "${FULL_DIR}"/lib/*.so*; do
    [ -f "${l}" ] && collect_deps "${l}"
  done
done

for target in "${FULL_DIR}/bin/TengWangge" "${FULL_DIR}/plugins/platforminputcontexts/libfcitxplatforminputcontextplugin.so"; do
  MISSING="$(LD_LIBRARY_PATH="${FULL_DIR}/lib" ldd "${target}" | grep "not found" || true)"
  if [ -n "${MISSING}" ]; then
    echo "MISSING LIBS in ${target}: ${MISSING}" >&2
    exit 1
  fi
done

# 轻量升级包（仅二进制、启动脚本、桌面入口与部署说明）
mkdir -p "${LITE_DIR}/bin" "${LITE_DIR}/share/applications" "${LITE_DIR}/share/icons/hicolor/scalable/apps"
cp "${FULL_DIR}/bin/TengWangge" "${LITE_DIR}/bin/TengWangge"
cp "${SRC_DIR}/scripts/TengWangge.sh" "${LITE_DIR}/TengWangge.sh"
chmod +x "${LITE_DIR}/bin/TengWangge" "${LITE_DIR}/TengWangge.sh"
cp "${SRC_DIR}/packaging/TengWangge.desktop" "${LITE_DIR}/share/applications/"
cp "${SRC_DIR}/packaging/tengwangge.svg" "${LITE_DIR}/share/icons/hicolor/scalable/apps/"
cp "${SRC_DIR}/docs/DEPLOYMENT.md" "${LITE_DIR}/DEPLOY.md"

# 零源码与启动冒烟校验
SRC_COUNT="$(find "${FULL_DIR}" "${LITE_DIR}" \( -name '*.cpp' -o -name '*.h' -o -name 'CMakeLists.txt' \) | wc -l)"
test "${SRC_COUNT}" -eq 0
QT_QPA_PLATFORM=offscreen "${FULL_DIR}/TengWangge.sh" --version

cd "${STAGE_ROOT}"
tar -czf "${OUT_DIR}/${FULL_NAME}.tar.gz" "${FULL_NAME}"
tar -czf "${OUT_DIR}/${LITE_NAME}.tar.gz" "${LITE_NAME}"
(
  cd "${OUT_DIR}"
  sha256sum "${FULL_NAME}.tar.gz" > "${FULL_NAME}.tar.gz.sha256"
  sha256sum "${LITE_NAME}.tar.gz" > "${LITE_NAME}.tar.gz.sha256"
  cat "${FULL_NAME}.tar.gz.sha256" "${LITE_NAME}.tar.gz.sha256"
)
