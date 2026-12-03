#!/usr/bin/env bash
# 构建当前版本并链接到 ~/.local/bin/appimage-manager。
# 改完代码跑一次这个脚本即可，不需要 nixos-rebuild；nix 增量构建通常几十秒。
#
#   AIM_LOCAL_PREFIX  安装前缀，默认 ~/.local
#
# gcroot 在 $PREFIX/opt/appimage-manager，nix-collect-garbage 不会删掉正在使用的版本。
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
PREFIX=${AIM_LOCAL_PREFIX:-$HOME/.local}
LINK=$PREFIX/opt/appimage-manager

mkdir -p "$PREFIX/bin" "$PREFIX/opt"
STORE=$(AIM_OUT_LINK="$LINK" "$ROOT/scripts/build.sh" | tail -n 1)
ln -sfn "$LINK/bin/appimage-manager" "$PREFIX/bin/appimage-manager"

# A desktop entry and icon in the user's data dir, so the dock/taskbar can match the
# window app_id even when the package was never deployed system-wide.
DATA=${XDG_DATA_HOME:-$HOME/.local/share}
mkdir -p "$DATA/applications" "$DATA/icons/hicolor/scalable/apps"
ln -sfn "$LINK/share/applications/appimage-manager.desktop" "$DATA/applications/appimage-manager.desktop"
ln -sfn "$LINK/share/icons/hicolor/scalable/apps/appimage-manager.svg" \
  "$DATA/icons/hicolor/scalable/apps/appimage-manager.svg"
if command -v update-desktop-database >/dev/null 2>&1; then
  update-desktop-database "$DATA/applications" >/dev/null 2>&1 || true
fi

printf 'linked %s -> %s\n' "$PREFIX/bin/appimage-manager" "$(readlink -f "$PREFIX/bin/appimage-manager")"
printf 'desktop %s\n' "$DATA/applications/appimage-manager.desktop"
printf 'built  %s\n' "$STORE"
