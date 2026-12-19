# Shared Qt isolation for portable WebTILP Qt packages.
# Source with WEBTILP_ROOT set to the package root (tarball) or $APPDIR/usr (AppImage).
#
# Critical on Kubuntu/Plasma: the desktop session often exports QT_PLUGIN_PATH /
# QML2_IMPORT_PATH pointing at *system* Qt (e.g. 6.10). Our binary links an older
# bundled Qt — loading system plugins then aborts with "incompatible Qt library".
#
# Also: Plasma Wayland + bundled Qt 6.4 GL often yields a titled but black window.
# Default to xcb (XWayland) + software Quick unless the user opts in.

: "${WEBTILP_ROOT:?WEBTILP_ROOT must be set}"

# Prefer bundled libs exclusively (keep glibc from the host).
export LD_LIBRARY_PATH="${WEBTILP_ROOT}/lib"

# Interpose libusb for stock libticables: skip redundant set_configuration and
# detach kernel drivers before claim_interface (fixes Resource busy on CE).
if [[ -f "${WEBTILP_ROOT}/lib/libwebtlp_usb_shim.so" ]]; then
  export LD_PRELOAD="${WEBTILP_ROOT}/lib/libwebtlp_usb_shim.so${LD_PRELOAD:+:$LD_PRELOAD}"
fi

# Wipe session Qt paths, then point only at the bundle.
unset QT_PLUGIN_PATH QT_QPA_PLATFORM_PLUGIN_PATH
unset QML2_IMPORT_PATH QML_IMPORT_PATH QT_QML_IMPORT_PATH

export QT_PLUGIN_PATH="${WEBTILP_ROOT}/plugins"
export QT_QPA_PLATFORM_PLUGIN_PATH="${WEBTILP_ROOT}/plugins/platforms"
export QML2_IMPORT_PATH="${WEBTILP_ROOT}/qml"
export QML_IMPORT_PATH="${WEBTILP_ROOT}/qml"

# Portable defaults — override with WEBTILP_WAYLAND=1 / WEBTILP_GL=1 if desired.
if [[ -z "${QT_QPA_PLATFORM:-}" ]]; then
  if [[ "${WEBTILP_WAYLAND:-}" == "1" && -f "${WEBTILP_ROOT}/plugins/platforms/libqwayland-generic.so" ]]; then
    export QT_QPA_PLATFORM="wayland"
  else
    export QT_QPA_PLATFORM="xcb"
  fi
fi

if [[ -z "${QT_QUICK_BACKEND:-}" && -z "${QSG_RHI_BACKEND:-}" && "${WEBTILP_GL:-}" != "1" ]]; then
  export QT_QUICK_BACKEND="software"
fi

# Show tilibs INFO (endpoints, DUSB handshake). Override with G_MESSAGES_DEBUG=.
if [[ -z "${G_MESSAGES_DEBUG:-}" ]]; then
  export G_MESSAGES_DEBUG="ticables ticalcs"
fi

# Optional: QT_DEBUG_PLUGINS=1 to verify plugins load from WEBTILP_ROOT.
