#!/usr/bin/env bash
# Install or remove WebTILP Qt on Kubuntu.
# The portable AppImage does not need this script.
set -euo pipefail

MODE="user"
ACTION="install"
SKIP_UDEV=0
PREFIX_OVERRIDE=""

usage() {
  cat << 'EOF'
Install WebTILP Qt on Kubuntu.

  ./install-kubuntu.sh              install for the current user
  ./install-kubuntu.sh --user       same as the default
  ./install-kubuntu.sh --system     install for every user (uses sudo)
  ./install-kubuntu.sh --uninstall  remove the current-user install
  ./install-kubuntu.sh --system --uninstall

The AppImage can still be run without installing:
  chmod +x webtlp-qt-*-linux-x86_64.AppImage
  ./webtlp-qt-*-linux-x86_64.AppImage

User install writes:
  ~/.local/opt/webtlp-qt
  ~/.local/bin/webtlp-qt
  ~/.local/share/applications/org.webtlp.qt.desktop

System install writes:
  /opt/webtlp-qt
  /usr/local/bin/webtlp-qt
  /usr/share/applications/org.webtlp.qt.desktop

Both installs copy the udev rules to /etc/udev/rules.d/ and reload udev.
Uninstall removes the app, launcher, and those udev rules. It does not
delete calculator files in ~/Documents/WebTILP.

Run this script from the extracted tarball, or from the folder that
contains the tarball and this script.
EOF
}

while [[ $# -gt 0 ]]; do
  case "$1" in
    --user) MODE="user" ;;
    --system) MODE="system" ;;
    --uninstall) ACTION="uninstall" ;;
    --skip-udev) SKIP_UDEV=1 ;;
    --prefix)
      shift
      PREFIX_OVERRIDE="${1:-}"
      [[ -n "$PREFIX_OVERRIDE" ]] || { echo "install-kubuntu: --prefix needs a directory" >&2; exit 2; }
      ;;
    -h|--help) usage; exit 0 ;;
    *)
      echo "install-kubuntu: unknown option: $1" >&2
      usage >&2
      exit 2
      ;;
  esac
  shift
done

HERE="$(cd "$(dirname "$0")" && pwd)"

if [[ "$MODE" == "system" && "$(id -u)" -ne 0 ]]; then
  sudo_args=(--system)
  [[ "$ACTION" == "uninstall" ]] && sudo_args+=(--uninstall)
  [[ "$SKIP_UDEV" == "1" ]] && sudo_args+=(--skip-udev)
  [[ -n "$PREFIX_OVERRIDE" ]] && sudo_args+=(--prefix "$PREFIX_OVERRIDE")
  exec sudo -- "$0" "${sudo_args[@]}"
fi

if [[ "$MODE" == "user" ]]; then
  PREFIX="${PREFIX_OVERRIDE:-$HOME/.local/opt/webtlp-qt}"
  BIN_DIR="$HOME/.local/bin"
  DESKTOP_DIR="$HOME/.local/share/applications"
  ICON_DIR="$HOME/.local/share/icons/hicolor/64x64/apps"
else
  PREFIX="${PREFIX_OVERRIDE:-/opt/webtlp-qt}"
  BIN_DIR="/usr/local/bin"
  DESKTOP_DIR="/usr/share/applications"
  ICON_DIR="/usr/share/icons/hicolor/64x64/apps"
fi

BIN_LINK="$BIN_DIR/webtlp-qt"
DESKTOP_FILE="$DESKTOP_DIR/org.webtlp.qt.desktop"
ICON_FILE="$ICON_DIR/webtlp-qt.png"
UDEV_DEST="/etc/udev/rules.d/69-webtlp-qt.rules"

need_payload() {
  local dir="$1"
  [[ -x "$dir/run-webtlp-qt.sh" && -x "$dir/bin/webtlp-qt" && -f "$dir/udev/69-webtlp-qt.rules" ]]
}

find_tarball() {
  local found
  found="$(ls -1 "$HERE"/webtlp-qt-*-linux-x86_64.tar.gz 2>/dev/null | sort -V | tail -1 || true)"
  [[ -n "$found" ]] && printf '%s\n' "$found"
}

install_udev() {
  local rules="$1"
  if [[ "$SKIP_UDEV" == "1" ]]; then
    echo "Skipping udev rules."
    return
  fi
  if [[ "$(id -u)" -eq 0 ]]; then
    mkdir -p /etc/udev/rules.d
    cp -a "$rules" "$UDEV_DEST"
    reload_udev
  else
    sudo mkdir -p /etc/udev/rules.d
    sudo cp -a "$rules" "$UDEV_DEST"
    reload_udev
  fi
  echo "Installed udev rules at $UDEV_DEST"
  echo "Unplug and replug the calculator cable."
}

reload_udev() {
  local runner=()
  if [[ "$(id -u)" -ne 0 ]]; then
    runner=(sudo)
  fi
  if command -v udevadm >/dev/null 2>&1 \
    && "${runner[@]}" udevadm control --reload-rules \
    && "${runner[@]}" udevadm trigger; then
    return
  fi
  echo "If USB access does not change, unplug and replug the cable, or reboot."
}

remove_udev() {
  if [[ "$SKIP_UDEV" == "1" ]]; then
    echo "Skipping udev removal."
    return
  fi
  if [[ ! -e "$UDEV_DEST" ]]; then
    return
  fi
  if [[ "$(id -u)" -eq 0 ]]; then
    rm -f "$UDEV_DEST"
    reload_udev
  else
    sudo rm -f "$UDEV_DEST"
    reload_udev
  fi
  echo "Removed $UDEV_DEST"
}

write_desktop() {
  mkdir -p "$DESKTOP_DIR" "$ICON_DIR" "$BIN_DIR"
  if [[ -f "$PREFIX/share/icons/webtlp-qt.png" ]]; then
    cp -a "$PREFIX/share/icons/webtlp-qt.png" "$ICON_FILE"
  fi
  cat > "$DESKTOP_FILE" << EOF
[Desktop Entry]
Type=Application
Name=WebTILP
GenericName=TI calculator link
Comment=Native USB transfer for TI calculators
Exec=$PREFIX/run-webtlp-qt.sh
Icon=$ICON_FILE
Terminal=false
Categories=Utility;Education;Qt;KDE;
Keywords=TI;calculator;tilp;USB;
StartupNotify=true
EOF
  chmod 644 "$DESKTOP_FILE"
  ln -sfn "$PREFIX/run-webtlp-qt.sh" "$BIN_LINK"
  if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database "$DESKTOP_DIR" >/dev/null 2>&1 || true
  fi
}

if [[ "$ACTION" == "uninstall" ]]; then
  rm -f "$BIN_LINK" "$DESKTOP_FILE" "$ICON_FILE"
  rm -rf "$PREFIX"
  remove_udev
  echo "Removed WebTILP Qt from $PREFIX"
  exit 0
fi

PAYLOAD=""
EXTRACT_DIR=""
cleanup() {
  if [[ -n "$EXTRACT_DIR" ]]; then
    rm -rf "$EXTRACT_DIR"
  fi
}
trap cleanup EXIT

if need_payload "$HERE"; then
  PAYLOAD="$HERE"
else
  TARBALL="$(find_tarball || true)"
  if [[ -z "${TARBALL:-}" ]]; then
    echo "install-kubuntu: no extracted package or tarball next to this script." >&2
    echo "Extract the tarball and run ./install-kubuntu.sh from that folder," >&2
    echo "or keep this script beside webtlp-qt-*-linux-x86_64.tar.gz." >&2
    exit 1
  fi
  EXTRACT_DIR="$(mktemp -d)"
  tar -xzf "$TARBALL" -C "$EXTRACT_DIR"
  PAYLOAD="$(find "$EXTRACT_DIR" -mindepth 1 -maxdepth 1 -type d | head -1)"
  if ! need_payload "$PAYLOAD"; then
    echo "install-kubuntu: tarball is missing the app, launcher, or udev rules." >&2
    exit 1
  fi
fi

rm -rf "$PREFIX"
mkdir -p "$PREFIX"
cp -a "$PAYLOAD"/. "$PREFIX"/
chmod +x "$PREFIX/run-webtlp-qt.sh" "$PREFIX/bin/webtlp-qt"
write_desktop
install_udev "$PREFIX/udev/69-webtlp-qt.rules"

echo "Installed WebTILP Qt in $PREFIX"
echo "Launcher: $DESKTOP_FILE"
echo "Command: $BIN_LINK"
echo "The portable AppImage can still be run without this install."
