#!/usr/bin/env bash
# 构建 AppImage Manager（flake）。
#
# 用法：scripts/build.sh [--rebuild]
#   --rebuild           强制重新编译（默认走 nix 增量缓存）
#   AIM_OUT_LINK=...    构建结果链接路径，默认 /tmp/aim-result
#   AIM_BUILD_LOG=...   构建日志路径，默认 /tmp/aim-build.log
#
# 输出最后一行是 store 路径；`grep -c warning:` 那行是编译警告数。
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT_LINK=${AIM_OUT_LINK:-/tmp/aim-result}
LOG=${AIM_BUILD_LOG:-/tmp/aim-build.log}
mkdir -p "$(dirname "$LOG")"

ARGS=(-L)
if [[ "${1:-}" == "--rebuild" ]]; then
  ARGS+=(--rebuild)
fi

cd "$ROOT"
nix build .# "${ARGS[@]}" -o "$OUT_LINK" > "$LOG" 2>&1 || {
  tail -40 "$LOG"
  exit 1
}
grep -c "warning:" "$LOG" || true
readlink -f "$OUT_LINK"
