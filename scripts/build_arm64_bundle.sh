#!/usr/bin/env bash
# 在 openEuler 22.03 LTS ARM64 容器内构建带完整 Qt5 与 fcitx/ibus 中文输入法插件的免源码部署包。
set -euo pipefail

unset http_proxy https_proxy HTTP_PROXY HTTPS_PROXY ALL_PROXY all_proxy
sed -i 's|http://repo.openeuler.org|https://mirrors.tuna.tsinghua.edu.cn/openeuler|g' /etc/yum.repos.d/*.repo 2>/dev/null || true
dnf install -y -q gcc-c++ cmake make qt5-qtbase-devel qt5-qtsvg-devel fcitx-qt5 binutils tar gzip procps-ng

rm -rf /tmp/tw_src && cp -a /src /tmp/tw_src
cd /tmp/tw_src
cmake -S . -B build_arm64 -DCMAKE_BUILD_TYPE=Release -DTENGWANGGE_BUILD_TESTS=OFF -DTENGWANGGE_WARNINGS_AS_ERRORS=ON
cmake --build build_arm64 -j"$(nproc)"

STAGE=/tmp/TengWangge-2.0.0-kylin-aarch64
rm -rf "$STAGE"
mkdir -p "$STAGE/bin" "$STAGE/lib" \
  "$STAGE/plugins/platforms" \
  "$STAGE/plugins/imageformats" \
  "$STAGE/plugins/iconengines" \
  "$STAGE/plugins/xcbglintegrations" \
  "$STAGE/plugins/platforminputcontexts" \
  "$STAGE/share" \
  "$STAGE/doc"

cp build_arm64/src/app/TengWangge "$STAGE/bin/"
strip --strip-unneeded "$STAGE/bin/TengWangge" || true
cp scripts/TengWangge.sh "$STAGE/TengWangge.sh"
cp scripts/qt.conf "$STAGE/bin/qt.conf"
chmod +x "$STAGE/bin/TengWangge" "$STAGE/TengWangge.sh"
cp docs/DEPLOYMENT.md "$STAGE/doc/" 2>/dev/null || true
if [ -d resources/showcase ]; then
  cp -a resources/showcase "$STAGE/share/"
  test -f "$STAGE/share/showcase/index.html"
  test -f "$STAGE/share/showcase/audio/ch01_overview.wav"
fi

QT_PLUGINS=$(qmake-qt5 -query QT_INSTALL_PLUGINS 2>/dev/null || echo /usr/lib64/qt5/plugins)
copy_plugin() {
  local sub="$1" name="$2"
  [ -f "$QT_PLUGINS/$sub/$name" ] && cp -a "$QT_PLUGINS/$sub/$name" "$STAGE/plugins/$sub/" || true
}
# 仅按需白名单拷贝实际使用的 Qt5 插件，防止误带虚拟键盘/Wayland 拖入无用 QML/Quick 运行时
for p in libqxcb.so libqoffscreen.so libqminimal.so; do copy_plugin platforms "$p"; done
for p in libfcitxplatforminputcontextplugin.so libfcitx5platforminputcontextplugin.so libibusplatforminputcontextplugin.so libcomposeplatforminputcontextplugin.so; do copy_plugin platforminputcontexts "$p"; done
for p in libqsvg.so libqjpeg.so libqgif.so libqico.so; do copy_plugin imageformats "$p"; done
for p in libqsvgicon.so; do copy_plugin iconengines "$p"; done
for p in libqxcb-glx-integration.so; do copy_plugin xcbglintegrations "$p"; done

# 强制校验 fcitx 中文输入法插件必须存在，防止后续打包遗漏
test -f "$STAGE/plugins/platforminputcontexts/libfcitxplatforminputcontextplugin.so"

collect_deps() {
  ldd "$1" 2>/dev/null | awk '/=> \//{print $3}' | while read -r lib; do
    base=$(basename "$lib")
    case "$base" in
      libc.so*|libm.so*|libdl.so*|librt.so*|libpthread.so*|libresolv.so*|ld-linux*|libstdc++.so*|libgcc_s.so*|libGL*.so*|libEGL*.so*|libdrm*.so*|libX11*.so*|libxcb.so*)
        continue ;;
    esac
    if [ -f "$lib" ] && [ ! -e "$STAGE/lib/$base" ]; then
      cp -L "$lib" "$STAGE/lib/$base"
    fi
  done
}

collect_deps "$STAGE/bin/TengWangge"
for p in "$STAGE"/plugins/*/*.so; do
  [ -f "$p" ] && collect_deps "$p"
done
for pass in 1 2; do
  for l in "$STAGE"/lib/*.so*; do
    [ -f "$l" ] && collect_deps "$l"
  done
done

for target in "$STAGE/bin/TengWangge" "$STAGE/plugins/platforminputcontexts/libfcitxplatforminputcontextplugin.so"; do
  MISSING=$(LD_LIBRARY_PATH="$STAGE/lib" ldd "$target" | grep "not found" || true)
  if [ -n "$MISSING" ]; then
    echo "MISSING LIBS in $target: $MISSING"
    exit 1
  fi
done

HOME=/tmp/tw_home XDG_DATA_HOME=/tmp/tw_home/.local/share QT_QPA_PLATFORM=offscreen "$STAGE/TengWangge.sh" --version
HOME=/tmp/tw_home XDG_DATA_HOME=/tmp/tw_home/.local/share QT_QPA_PLATFORM=offscreen "$STAGE/TengWangge.sh" --tool deploy --screenshot /tmp/arm64_deploy.png
test -s /tmp/arm64_deploy.png

cd /tmp
tar -czf /out/TengWangge-2.0.0-kylin-aarch64.tar.gz TengWangge-2.0.0-kylin-aarch64
(cd /out && sha256sum TengWangge-2.0.0-kylin-aarch64.tar.gz > TengWangge-2.0.0-kylin-aarch64.tar.gz.sha256)
ls -la "$STAGE/plugins/platforminputcontexts/"
cat /out/TengWangge-2.0.0-kylin-aarch64.tar.gz.sha256
