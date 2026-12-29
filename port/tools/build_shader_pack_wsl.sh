#!/usr/bin/env bash
set -euo pipefail

PORT="${PORT:-$(cd "$(dirname "$0")/.." && pwd)}"
WORK="${WORK:-/mnt/e/mad-max-nx-work}"
ST="${ST:-$WORK/shader-tools}"

mkdir -p "$ST/sdk/include/spirv_cross" "$ST/sdk/lib" "$ST/lz4-inst/include" "$ST/lz4-inst/lib"
cp -f "$ST/spirv-cross"/*.hpp "$ST/spirv-cross"/*.h "$ST/sdk/include/spirv_cross/"
cp -f "$ST/spirv-cross-build"/libspirv-cross-*.a "$ST/sdk/lib/"

if [ ! -d "$ST/lz4" ]; then
  git clone --depth 1 --branch v1.10.0 https://github.com/lz4/lz4.git "$ST/lz4"
fi
gcc -O3 -c "$ST/lz4/lib/lz4.c" -o "$ST/lz4-inst/lz4.o"
gcc -O3 -c "$ST/lz4/lib/lz4hc.c" -o "$ST/lz4-inst/lz4hc.o"
ar rcs "$ST/lz4-inst/lib/liblz4.a" "$ST/lz4-inst/lz4.o" "$ST/lz4-inst/lz4hc.o"
cp -f "$ST/lz4/lib/lz4.h" "$ST/lz4/lib/lz4hc.h" "$ST/lz4-inst/include/"

echo "=== Building host libgcn_recompiler.a (clang 18) ==="
if [ ! -f "$ST/gcn-build/build.ninja" ]; then
  cmake -G Ninja -S "$PORT/base/third_party/gcn-recompiler" -B "$ST/gcn-build" \
    -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
    -DCMAKE_BUILD_TYPE=Release -DGCN_BUILD_TOOLS=OFF \
    -DGCN_SPIRV_CROSS_DIR="$ST/sdk/include/spirv_cross"
fi
ninja -C "$ST/gcn-build" -j "$(nproc)" gcn_recompiler
cat "$ST/gcn-build/gcn_build_id.h"

echo "=== Building tools/shaders/pack (clang 18) ==="
if [ ! -f "$ST/tools-build/build.ninja" ]; then
  cmake -G Ninja -S "$PORT/tools/shaders" -B "$ST/tools-build" \
    -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
    -DCMAKE_BUILD_TYPE=Release \
    -DSDK="$ST/sdk" -DLZ4="$ST/lz4-inst" \
    -DRECOMPILER="$ST/gcn-build/libgcn_recompiler.a" \
    -DGAME_SHADERS="$PORT/games/madmax/natives/shaders.c"
fi
ninja -C "$ST/tools-build" -j "$(nproc)" pack
ls -lh "$ST/tools-build/pack"
