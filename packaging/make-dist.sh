#!/usr/bin/env bash
# Build a downloadable WebTILP Qt package for Kubuntu/Ubuntu x86_64.
# Bundles Qt + tilibs + QML/plugins and isolates them from system Qt
# (required on Kubuntu 26.04 / Qt 6.10 hosts).
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD_DIR="${BUILD_DIR:-$ROOT/build}"
STAGE_ROOT="${STAGE_ROOT:-$ROOT/packaging/dist}"
VERSION="${VERSION:-0.2.1}"
ARCH="$(uname -m)"
NAME="webtlp-qt-${VERSION}-linux-${ARCH}"
STAGE="$STAGE_ROOT/$NAME"
TOOLS="$STAGE_ROOT/tools"

echo "==> Configuring Release build"
cmake -S "$ROOT" -B "$BUILD_DIR" -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build "$BUILD_DIR"

BIN="$BUILD_DIR/webtlp-qt"
test -x "$BIN"

echo "==> Staging $NAME"
rm -rf "$STAGE"
mkdir -p "$STAGE"/{bin,lib,qml,plugins,udev,share/applications,share/icons,docs}

# Build USB shim into stage/lib before other copies that assume lib/ exists.
gcc -shared -fPIC -O2 -o "$STAGE/lib/libwebtlp_usb_shim.so" \
  "$ROOT/packaging/usb-shim/webtlp_usb_shim.c" \
  $(pkg-config --cflags --libs libusb-1.0) -ldl

cp -a "$BIN" "$STAGE/bin/webtlp-qt"
cp -a "$ROOT/packaging/udev/69-webtlp-qt.rules" "$STAGE/udev/"
cp -a "$ROOT/packaging/org.webtlp.qt.desktop" "$STAGE/share/applications/"
cp -a "$ROOT/packaging/webtlp-qt.png" "$STAGE/share/icons/webtlp-qt.png"
cp -a "$ROOT/packaging/install-kubuntu.sh" "$STAGE/install-kubuntu.sh"
chmod +x "$STAGE/install-kubuntu.sh"
cp -a "$ROOT/README.md" "$STAGE/docs/README.md"
cp -a "$ROOT/packaging/qt-runtime-env.sh" "$STAGE/qt-runtime-env.sh"

# qt.conf next to the binary — strongest isolation from system Qt plugin paths.
cat > "$STAGE/bin/qt.conf" << 'EOF'
[Paths]
Prefix = ..
Libraries = lib
Plugins = plugins
QmlImports = qml
Qml2Imports = qml
EOF

copy_deps() {
  local src="$1"
  ldd "$src" 2>/dev/null | awk '/=> \// {print $3} /^\// {print $1}' | while read -r lib; do
    [[ -z "$lib" || ! -f "$lib" ]] && continue
    base="$(basename "$lib")"
    case "$base" in
      ld-linux*|libc.so*|libm.so*|libdl.so*|libpthread.so*|libresolv.so*|librt.so*|libgcc_s.so*|libstdc++.so*)
        continue
        ;;
    esac
    if [[ ! -e "$STAGE/lib/$base" ]]; then
      cp -aL "$lib" "$STAGE/lib/$base"
    fi
  done
}

copy_deps "$STAGE/bin/webtlp-qt"
for _ in 1 2 3 4; do
  for lib in "$STAGE/lib"/*.so*; do
    [[ -f "$lib" ]] || continue
    copy_deps "$lib"
  done
done

# Bundle Qt QML modules used by the app.
QML_SRC="${QML_SRC:-/usr/lib/${ARCH}-linux-gnu/qt6/qml}"
if [[ -d "$QML_SRC" ]]; then
  for mod in QtQuick QtQml Qt; do
    if [[ -d "$QML_SRC/$mod" ]]; then
      rsync -a "$QML_SRC/$mod" "$STAGE/qml/" 2>/dev/null || cp -a "$QML_SRC/$mod" "$STAGE/qml/"
    fi
  done
fi

# Qt plugins (platforms incl. xcb + wayland, integrations, imageformats).
PLUGIN_SRC="${PLUGIN_SRC:-/usr/lib/${ARCH}-linux-gnu/qt6/plugins}"
if [[ -d "$PLUGIN_SRC" ]]; then
  for p in platforms xcbglintegrations wayland-shell-integration wayland-decoration-client \
           wayland-graphics-integration-client imageformats iconengines tls networkinformation; do
    if [[ -d "$PLUGIN_SRC/$p" ]]; then
      cp -a "$PLUGIN_SRC/$p" "$STAGE/plugins/"
    fi
  done
  find "$STAGE/plugins" -name '*.so*' -type f | while read -r plug; do
    copy_deps "$plug"
  done
  for _ in 1 2 3; do
    for lib in "$STAGE/lib"/*.so*; do
      [[ -f "$lib" ]] || continue
      copy_deps "$lib"
    done
  done
fi

# Also ensure QML plugin .so deps are bundled.
find "$STAGE/qml" -name '*.so*' -type f 2>/dev/null | while read -r qso; do
  copy_deps "$qso"
done

# Wrapper: exclusive bundled Qt paths (do not append system QT_PLUGIN_PATH).
cat > "$STAGE/run-webtlp-qt.sh" << 'RUN'
#!/usr/bin/env bash
set -euo pipefail
HERE="$(cd "$(dirname "$(readlink -f "$0")")" && pwd)"
# shellcheck source=/dev/null
WEBTILP_ROOT="$HERE" source "$HERE/qt-runtime-env.sh"
exec "$HERE/bin/webtlp-qt" "$@"
RUN
chmod +x "$STAGE/run-webtlp-qt.sh"

sed -e "s/@VERSION@/${VERSION}/g" -e "s/@NAME@/${NAME}/g" \
  "$ROOT/packaging/INSTALL-KUBUNTU.md.in" > "$STAGE/INSTALL-KUBUNTU.md"
cp -a "$STAGE/INSTALL-KUBUNTU.md" "$STAGE/docs/INSTALL-KUBUNTU.md"

cat > "$STAGE/SOURCE.txt" << EOF
WebTILP Qt ${VERSION}
Built on Ubuntu 24.04 against system Qt 6.4 + apt tilibs (GPLv2).
Runtime isolation via bin/qt.conf + qt-runtime-env.sh (no system Qt plugins).
EOF

echo "==> Creating tarball"
mkdir -p "$STAGE_ROOT"
(
  cd "$STAGE_ROOT"
  tar -czf "${NAME}.tar.gz" "$NAME"
)

# --- AppImage via linuxdeploy + linuxdeploy-plugin-qt ---
APPIMAGE_OUT="$STAGE_ROOT/${NAME}.AppImage"
mkdir -p "$TOOLS"
LINUXDEPLOY="$TOOLS/linuxdeploy-x86_64.AppImage"
LINUXDEPLOY_QT="$TOOLS/linuxdeploy-plugin-qt-x86_64.AppImage"

fetch_tool() {
  local url="$1" dest="$2"
  if [[ ! -x "$dest" ]]; then
    echo "==> Fetching $(basename "$dest")"
    curl -fsSL -o "$dest" "$url"
    chmod +x "$dest"
  fi
}

fetch_tool \
  "https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-x86_64.AppImage" \
  "$LINUXDEPLOY"
fetch_tool \
  "https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases/download/continuous/linuxdeploy-plugin-qt-x86_64.AppImage" \
  "$LINUXDEPLOY_QT"

APPDIR="$STAGE_ROOT/AppDir"
rm -rf "$APPDIR"
mkdir -p "$APPDIR/usr/bin" \
  "$APPDIR/usr/share/applications" \
  "$APPDIR/usr/share/icons/hicolor/64x64/apps" \
  "$APPDIR/apprun-hooks"

cp -a "$STAGE/bin/webtlp-qt" "$APPDIR/usr/bin/"
# qt.conf for AppImage layout: binary in usr/bin, plugins under usr/plugins after deploy
cat > "$APPDIR/usr/bin/qt.conf" << 'EOF'
[Paths]
Prefix = ..
Libraries = lib
Plugins = plugins
QmlImports = qml
Qml2Imports = qml
EOF

mkdir -p "$APPDIR/usr/share/webtlp/udev"
cp -a "$STAGE/udev/69-webtlp-qt.rules" "$APPDIR/usr/share/webtlp/udev/"
cp -a "$STAGE/INSTALL-KUBUNTU.md" "$APPDIR/usr/share/webtlp/"
cp -a "$STAGE/install-kubuntu.sh" "$APPDIR/usr/share/webtlp/"
cp -a "$STAGE/share/applications/org.webtlp.qt.desktop" "$APPDIR/usr/share/applications/"
sed -i 's/^Exec=.*/Exec=webtlp-qt/' "$APPDIR/usr/share/applications/org.webtlp.qt.desktop"
sed -i 's/^Icon=.*/Icon=webtlp-qt/' "$APPDIR/usr/share/applications/org.webtlp.qt.desktop"
cp -a "$ROOT/packaging/webtlp-qt.png" "$APPDIR/usr/share/icons/hicolor/64x64/apps/webtlp-qt.png"

# AppRun hook: force bundled Qt paths (runs before the real binary).
# linuxdeploy installs hooks from apprun-hooks/ into the final AppRun.
cat > "$APPDIR/apprun-hooks/00-webtlp-qt-env.sh" << 'HOOK'
# WebTILP: never use system Qt plugins/QML from the Plasma session.
# Prefer xcb + software Quick: Qt 6.4 Wayland + Plasma 6.10/NVIDIA often
# paints a titled but visually black window even when the scenegraph runs.
APPDIR="${APPDIR:-}"
if [[ -z "$APPDIR" ]]; then
  APPDIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
fi
export LD_LIBRARY_PATH="${APPDIR}/usr/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
if [[ -f "${APPDIR}/usr/lib/libwebtlp_usb_shim.so" ]]; then
  export LD_PRELOAD="${APPDIR}/usr/lib/libwebtlp_usb_shim.so${LD_PRELOAD:+:$LD_PRELOAD}"
fi
unset QT_PLUGIN_PATH QT_QPA_PLATFORM_PLUGIN_PATH QML2_IMPORT_PATH QML_IMPORT_PATH QT_QML_IMPORT_PATH
export QT_PLUGIN_PATH="${APPDIR}/usr/plugins"
export QT_QPA_PLATFORM_PLUGIN_PATH="${APPDIR}/usr/plugins/platforms"
export QML2_IMPORT_PATH="${APPDIR}/usr/qml"
export QML_IMPORT_PATH="${APPDIR}/usr/qml"
if [[ -z "${QT_QPA_PLATFORM:-}" ]]; then
  if [[ "${WEBTILP_WAYLAND:-}" == "1" && -f "${APPDIR}/usr/plugins/platforms/libqwayland-generic.so" ]]; then
    export QT_QPA_PLATFORM="wayland"
  else
    export QT_QPA_PLATFORM="xcb"
  fi
fi
if [[ -z "${QT_QUICK_BACKEND:-}" && -z "${QSG_RHI_BACKEND:-}" && "${WEBTILP_GL:-}" != "1" ]]; then
  export QT_QUICK_BACKEND="software"
fi
HOOK

echo "==> Building AppImage with linuxdeploy-plugin-qt"
(
  cd "$STAGE_ROOT"
  export PATH="$TOOLS:$PATH"
  export QMAKE="${QMAKE:-/usr/lib/${ARCH}-linux-gnu/qt6/bin/qmake6}"
  if [[ ! -x "$QMAKE" ]]; then
    QMAKE="$(command -v qmake6 || true)"
  fi
  export QMAKE
  # linuxdeploy-plugin-qt knobs — pull platform plugins explicitly
  export EXTRA_PLATFORM_PLUGINS="libqxcb.so;libqwayland-generic.so;libqwayland-egl.so;libqoffscreen.so"
  export EXTRA_QT_PLUGINS="platforms;xcbglintegrations;wayland-shell-integration;imageformats;iconengines;tls"

  # Pre-seed plugins/qml/lib from our stage so deploy has a complete set even if
  # the Qt plugin misses a module; plugin-qt will merge/dedupe.
  mkdir -p "$APPDIR/usr/lib" "$APPDIR/usr/plugins" "$APPDIR/usr/qml"
  cp -a "$STAGE/lib/." "$APPDIR/usr/lib/"
  cp -a "$STAGE/plugins/." "$APPDIR/usr/plugins/"
  cp -a "$STAGE/qml/." "$APPDIR/usr/qml/"

  if "$LINUXDEPLOY" --appimage-extract-and-run \
      --appdir "$APPDIR" \
      --executable "$APPDIR/usr/bin/webtlp-qt" \
      --desktop-file "$APPDIR/usr/share/applications/org.webtlp.qt.desktop" \
      --icon-file "$APPDIR/usr/share/icons/hicolor/64x64/apps/webtlp-qt.png" \
      --plugin qt \
      --output appimage; then
    built=$(ls -1t "$STAGE_ROOT"/*.AppImage 2>/dev/null | grep -v linuxdeploy | head -1 || true)
    if [[ -n "${built:-}" && "$built" != "$APPIMAGE_OUT" ]]; then
      mv -f "$built" "$APPIMAGE_OUT"
    fi
    # Ensure qt.conf survived deploy
    if [[ -d "$APPDIR/usr/bin" && ! -f "$APPDIR/usr/bin/qt.conf" ]]; then
      cat > "$APPDIR/usr/bin/qt.conf" << 'EOF'
[Paths]
Prefix = ..
Libraries = lib
Plugins = plugins
QmlImports = qml
Qml2Imports = qml
EOF
      # Rebuild AppImage if we had to patch — linuxdeploy already produced one;
      # also copy qt.conf into a quick re-pack if needed. For now warn.
      echo "==> WARNING: qt.conf missing after deploy; re-running output step"
      "$LINUXDEPLOY" --appimage-extract-and-run --appdir "$APPDIR" --output appimage || true
      built=$(ls -1t "$STAGE_ROOT"/*.AppImage 2>/dev/null | grep -v linuxdeploy | head -1 || true)
      [[ -n "${built:-}" ]] && mv -f "$built" "$APPIMAGE_OUT"
    fi
    echo "==> AppImage: $APPIMAGE_OUT"
  else
    echo "==> AppImage build failed" >&2
    exit 1
  fi
)

test -x "$APPIMAGE_OUT"
chmod +x "$APPIMAGE_OUT"

echo "==> Writing checksums"
(
  cd "$STAGE_ROOT"
  sha256sum "${NAME}.tar.gz" | tee "${NAME}.tar.gz.sha256"
  sha256sum "${NAME}.AppImage" | tee "${NAME}.AppImage.sha256"
)
mkdir -p "$STAGE_ROOT/udev"
cp -a "$STAGE/udev/69-webtlp-qt.rules" "$STAGE_ROOT/udev/"
cp -a "$STAGE/INSTALL-KUBUNTU.md" "$STAGE_ROOT/INSTALL-KUBUNTU.md"
cp -a "$STAGE/install-kubuntu.sh" "$STAGE_ROOT/install-kubuntu.sh"
chmod +x "$STAGE_ROOT/install-kubuntu.sh"
(
  cd "$STAGE_ROOT"
  sha256sum install-kubuntu.sh | tee install-kubuntu.sh.sha256
)

# Also seed AppDir with our carefully bundled plugins/qml/lib as a safety net,
# then note verification steps below.

echo "==> Done"
ls -lh "$STAGE_ROOT/${NAME}.tar.gz" "$STAGE_ROOT/${NAME}.tar.gz.sha256" 2>/dev/null || true
ls -lh "$APPIMAGE_OUT" 2>/dev/null || true
echo "STAGE_DIR=$STAGE"
echo "TARBALL=$STAGE_ROOT/${NAME}.tar.gz"
echo "APPIMAGE=$APPIMAGE_OUT"
