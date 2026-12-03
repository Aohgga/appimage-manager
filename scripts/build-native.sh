#!/usr/bin/env bash
# 原生构建（非 NixOS / 非 Nix）：把 noctalia 的 lib/ 放进源码树，再用 meson 构建。
#
# 用法：
#   scripts/build-native.sh [额外的 meson 参数...]
#
# 环境变量：
#   NOCTALIA_SRC  已有的 noctalia 源码根（默认 /tmp/noctalia，没有就 clone）
#   BUILD_DIR     构建目录（默认 <仓库>/build）
#   PREFIX        安装前缀（默认 /usr/local）
#
# 默认构建成「直接执行 AppImage」模式；Nix 构建才用 appimage-run。
# 需要显式覆盖时传 meson 参数：-Dappimage_runner=direct 或 =appimage-run。
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
BUILD_DIR=${BUILD_DIR:-$ROOT/build}
NOCTALIA_SRC=${NOCTALIA_SRC:-/tmp/noctalia}
PREFIX=${PREFIX:-/usr/local}

for tool in meson ninja pkg-config rsync git; do
  if ! command -v "$tool" >/dev/null 2>&1; then
    echo "缺少工具：$tool" >&2
    exit 1
  fi
done

# 1. UI 库：noctalia 的 lib/ 必须出现在源码树里（和 Nix 包的 postPatch 一样）。
if [[ ! -d "$ROOT/lib" ]]; then
  if [[ ! -d "$NOCTALIA_SRC/lib" ]]; then
    echo "缺少 noctalia 源码，克隆到 $NOCTALIA_SRC ..."
    git clone --depth 1 https://github.com/noctalia-dev/noctalia "$NOCTALIA_SRC"
  fi
  echo "复制 $NOCTALIA_SRC/lib -> $ROOT/lib"
  rsync -a --delete "$NOCTALIA_SRC/lib/" "$ROOT/lib/"
fi

# 2. 依赖检查（pkg-config 名），缺什么列什么。
missing=()
for dep in \
  wayland-client wayland-egl wayland-protocols \
  freetype2 fontconfig cairo cairo-ft pango pangocairo pangoft2 harfbuzz xkbcommon \
  glib-2.0 gio-2.0 nlohmann_json \
  librsvg-2.0 libwebp libwebpdemux libjxl libjxl_threads libcurl; do
  pkg-config --exists "$dep" || missing+=("$dep")
done

# EGL/GLES 二选一：有 libEGL 和 libGLESv2 最好，否则 libepoxy 可以顶替。
if ! pkg-config --exists egl && ! pkg-config --exists wayland-egl && ! pkg-config --exists epoxy; then
  missing+=("egl (or wayland-egl, or epoxy)")
fi
if ! pkg-config --exists glesv2 && ! pkg-config --exists epoxy; then
  missing+=("glesv2 (or epoxy)")
fi
if ! command -v wayland-scanner >/dev/null 2>&1; then
  missing+=("wayland-scanner (executable)")
fi
if ! printf '#include <stb/stb_image_resize2.h>\n' | ${CXX:-c++} -x c++ -E - >/dev/null 2>&1; then
  missing+=("stb headers (stb/stb_image_resize2.h)")
fi
if [[ ${#missing[@]} -gt 0 ]]; then
  printf '缺少依赖：\n' >&2
  printf '  - %s\n' "${missing[@]}" >&2
  echo '按发行版安装对应的 -dev/-devel 包后重试。' >&2
  exit 1
fi

# 3. 配置 + 构建。
if [[ ! -d "$BUILD_DIR" ]]; then
  meson setup "$BUILD_DIR" "$ROOT" --buildtype=release --prefix="$PREFIX" "$@"
else
  meson setup --reconfigure "$BUILD_DIR" "$ROOT" "$@"
fi
ninja -C "$BUILD_DIR"

printf '\n构建完成：%s/bin/appimage-manager\n' "$BUILD_DIR"
printf '安装：      sudo ninja -C %s install\n' "$BUILD_DIR"
printf '运行器：    默认直接执行 AppImage（Nix 构建才是 appimage-run）\n'
