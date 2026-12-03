#!/usr/bin/env bash
# 隔离 HOME/XDG 启动 AppImage Manager，启动 2 秒后截图，然后清理。
# 用法：scripts/verify-ui.sh [manager|settings|install] [输出路径] [AppImage路径]
#   install 模式需要第三个参数（要预览安装的 AppImage）。
set -euo pipefail

MODE=${1:-manager}
OUT=${2:-/tmp/aim-verify-$MODE.png}
APPIMAGE=${3:-}
BIN=${AIM_BIN:-$(readlink -f /tmp/aim-result)/bin/appimage-manager}
GRIM=${GRIM:-/nix/store/aya99332jpdk7hkd751v579aax1p0laz-grim-1.5.0/bin/grim}
export XDG_RUNTIME_DIR=${XDG_RUNTIME_DIR:-/run/user/1000}
export WAYLAND_DISPLAY=${WAYLAND_DISPLAY:-wayland-0}

TMP=$(mktemp -d /tmp/aim-verify-XXXXXX)
PID=""
cleanup() {
  [[ -n "$PID" ]] && kill "$PID" 2>/dev/null || true
  rm -rf "$TMP"
}
trap cleanup EXIT

mkdir -p "$TMP/config/appimage-manager" "$TMP/data" "$TMP/cache" "$TMP/home/Applications"
export HOME="$TMP/home" XDG_CONFIG_HOME="$TMP/config" XDG_DATA_HOME="$TMP/data" XDG_CACHE_HOME="$TMP/cache"
printf 'install_dir = "%s"\nlayout = 0\nlist_icon_size = 32\ngrid_icon_size = 96\nopacity = 1\ncorner_radius_scale = 1\nui_scale = 1\nscheme = 0\nuse_ssd = false\n' \
  "$TMP/home/Applications" > "$TMP/config/appimage-manager/config.toml"

case "$MODE" in
  install)
    [[ -n "$APPIMAGE" ]] || { echo "install 模式需要 AppImage 路径" >&2; exit 1; }
    "$BIN" "$APPIMAGE" >/dev/null 2>&1 &
    ;;
  settings)
    AIM_VIEW=settings "$BIN" >/dev/null 2>&1 &
    ;;
  manager)
    "$BIN" >/dev/null 2>&1 &
    ;;
  *)
    echo "未知模式：$MODE（manager|settings|install）" >&2
    exit 1
    ;;
esac
PID=$!

sleep "${AIM_WAIT:-2}"
"$GRIM" -o "${AIM_OUTPUT:-DP-1}" "$OUT"
echo "$OUT"
