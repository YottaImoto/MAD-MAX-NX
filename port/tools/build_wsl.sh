#!/usr/bin/env bash
set -euo pipefail

PORT="${PORT:-$(cd "$(dirname "$0")/.." && pwd)}"
WORK="${WORK:-/mnt/e/mad-max-nx-work}"
SYSROOT="${SYSROOT:-$WORK/sysroot}"

if [ ! -d "$SYSROOT/devkitA64/aarch64-none-elf/include/c++" ]; then
  echo "=== Extracting devkitA64 sysroot from docker image ==="
  mkdir -p "$SYSROOT/devkitA64" "$SYSROOT/libnx" "$SYSROOT/portlibs/switch"
  docker run --rm -v "$SYSROOT:/out" devkitpro/devkita64:latest bash -c \
    'cd /opt/devkitpro && cp -a devkitA64/aarch64-none-elf devkitA64/lib /out/devkitA64/ && cp -a libnx/include libnx/switch.specs /out/libnx/ && cp -a portlibs/switch/include /out/portlibs/switch/'
fi

echo "=== Sysroot C++ version ==="
ls "$SYSROOT/devkitA64/aarch64-none-elf/include/c++/"

mkdir -p "$PORT/out/shader"
if [ ! -f "$PORT/out/shader/gcn_build_id.h" ]; then
  echo '#define GCN_BUILD_ID "madmax-nx-0000000000000000000001"' > "$PORT/out/shader/gcn_build_id.h"
fi

cd "$PORT"
SYSROOT="$SYSROOT" python3 tools/configure.py switch --no-profile --no-werror

JOBS="$(nproc)"
echo "=== Running ninja -C out/switch -j $JOBS ==="
ninja -C out/switch -k 10 -j "$JOBS"
