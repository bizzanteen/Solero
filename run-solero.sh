#!/usr/bin/env bash
# Launch the executable published by the last successful local app build.
set -euo pipefail

QT_BASE="/home/linuxbrew/.linuxbrew/opt/qtbase"
export QT_PLUGIN_PATH="${QT_BASE}/share/qt/plugins:/home/linuxbrew/.linuxbrew/opt/qtimageformats/share/qt/plugins"
export QT_QPA_PLATFORM_PLUGIN_PATH="${QT_BASE}/share/qt/plugins/platforms"
export QML2_IMPORT_PATH="${QT_BASE}/share/qt/qml"
export QTWEBENGINEPROCESS_PATH=/home/linuxbrew/.linuxbrew/share/qt/libexec/QtWebEngineProcess
export QTWEBENGINE_RESOURCES_PATH=/home/linuxbrew/.linuxbrew/share/qt/resources
export QTWEBENGINE_LOCALES_PATH=/home/linuxbrew/.linuxbrew/share/qt/translations/qtwebengine_locales
export QTWEBENGINE_DISABLE_SANDBOX=1
export QTWEBENGINE_CHROMIUM_FLAGS="--disable-gpu-compositing --enable-gpu-rasterization"

# Wayland session defaults (harmless if already exported by the session).
export XDG_RUNTIME_DIR="${XDG_RUNTIME_DIR:-/run/user/$(id -u)}"
export WAYLAND_DISPLAY="${WAYLAND_DISPLAY:-wayland-0}"

ROOT="$(dirname "$(readlink -f "$0")")"
BIN="${ROOT}/build-latest"
if [[ ! -x "$BIN" ]]; then
    printf 'Solero has no published build. Build the solero target first.\n' >&2
    exit 1
fi
exec "$BIN" "$@"
