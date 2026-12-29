#!/usr/bin/env bash
set -euo pipefail

source "$(dirname "${BASH_SOURCE[0]}")/../game.sh"
HERE="$ROOT/tools/stand" OUT="$ROOT/out/stand" BUILD="${1:-out/shaders}"
DEKO3D="${DEKO3D:-$ROOT/../ref/deko3d}" FFMPEG="${FFMPEG:-/opt/homebrew/opt/ffmpeg}"
SDK="$(ls -d "$HOME"/VulkanSDK/*/macOS | tail -1)"
mkdir -p "$OUT/deko" "$OUT/render" "$OUT/inc" "$OUT/code"
ln -sfn "$ROOT/../sysroot/libnx/include/switch" "$OUT/inc/switch"
cp "$HERE/inc/switch.h" "$OUT/inc/switch.h"
COMPILE="nice -n 10 clang++ -target arm64-apple-macos15 -O1 -g -w -Wno-invalid-constexpr -DNDEBUG -I$OUT/inc -I$OUT/dk/include"
if [ ! -f "$OUT/deko/ready" ] || [ "$HERE/prepare.py" -nt "$OUT/deko/ready" ] || [ "$HERE/inc/switch.h" -nt "$OUT/deko/ready" ]; then
  rm -rf "$OUT/dk"
  cp -R "$DEKO3D" "$OUT/dk"
  python3 "$HERE/prepare.py" "$OUT/dk/source"
  for f in "$OUT"/dk/source/*.cpp "$OUT"/dk/source/maxwell/*.cpp; do
    $COMPILE -std=gnu++17 -fno-rtti -fno-exceptions -D__DK_INTERNAL__ -I"$OUT/dk/source" -I"$OUT/dk/source/maxwell" -I"$OUT/dk/generated" -c "$f" -o "$OUT/deko/$(basename "$f" .cpp).o"
  done
  touch "$OUT/deko/ready"
fi
cd "$ROOT"
tools/mac/build.sh mac
python3 "$HERE/shaders.py" "$BUILD/glsl" "$BUILD/all.bin" "$OUT/code"
L=base/third_party/gcn-recompiler
RENDER="-DHOST_MAC=1 -DFMT_USE_NONTYPE_TEMPLATE_ARGS=0 -fno-strict-aliasing -Ibase/recomp -Ibase/platform -Ibase/platform/switch -Ibase/runtime -Ibase/third_party -Ibase/third_party/lsfg-deko3d/include -Igenerated -I$L/include -I$L/src -I$L/externals/fmt/include -I$L/externals/magic_enum/include -I$L/externals/boost -I$L -I$L/externals/sirit/include -I$L/externals/sirit/src -I$L/externals/sirit/externals/SPIRV-Headers/include -I$L/externals/sirit/externals/SPIRV-Headers/include/spirv/unified1 -Iout/shader"
rm -f "$OUT"/render/*
for f in base/gpu/dk/*.cpp; do $COMPILE -std=c++23 $RENDER -Dgpu_label_write=stand_label_write -Drender_samples=dk_render_samples -c "$f" -o "$OUT/render/$(basename "$f").o"; done
for f in base/third_party/lsfg-deko3d/src/*.cpp; do $COMPILE -std=c++23 -Ibase/third_party/lsfg-deko3d/include -c "$f" -o "$OUT/render/frames_$(basename "$f").o"; done
for f in "$HERE"/*.cpp; do $COMPILE -std=c++23 $RENDER -c "$f" -o "$OUT/render/stand_$(basename "$f").o"; done
mv "$OUT/render/stand_heap.cpp.o" "$OUT/render/heap.o"
nm -m $(ls "$OUT"/render/stand_*.o | grep -v stand_own) | awk '/ external / && !/weak|undefined|private/ {print $NF}' > "$OUT/shown.txt"
ld -r -arch arm64 "$OUT"/render/stand_*.o -o "$OUT/render/stand.o" -exported_symbols_list "$OUT/shown.txt"
rm "$OUT"/render/stand_*.o
nice -n 10 clang -target arm64-apple-macos15 -O1 -g -w -I"$OUT/inc" -I"$OUT/dk/include" $RENDER -c base/gpu/dk/system.c -o "$OUT/render/system.c.o"
PLAIN="nice -n 10 clang -target arm64-apple-macos15 -O1 -g -w -std=gnu11 -fno-strict-aliasing -fwrapv -DHOST_MAC=1 -Ibase/recomp -Ibase/platform -Ibase/runtime -Ibase/third_party -Igenerated"
$PLAIN -Dreaddir=stand_readdir -c base/runtime/files.c -o "$OUT/render/files.c.o"
$PLAIN -Ibase/platform/mac -Dhost_pool_map=mac_pool_map -Dhost_wake=mac_wake -Dhost_wait=mac_wait -Dhost_reserve=mac_reserve -Dhost_release=mac_release -Dhost_memory_describe=mac_memory_describe "-DGAME_NAME=\"$GAME-nx\"" -c base/platform/mac/host_mac.c -o "$OUT/render/host_mac.c.o"
$PLAIN -Dqueue_trigger=stand_trigger -c base/gpu/pm4/processor.c -o "$OUT/render/processor.c.o"
OWN="runtime/files.c.o|platform/mac/host_mac.c.o|gpu/pm4/processor.c.o" MOVIES=""
if [ -d "$FFMPEG/include" ]; then
  for f in base/platform/switch/video_switch.c "$HERE/movie_unit.c"; do
    $PLAIN -Ibase/platform/switch -I"$FFMPEG/include" -DAV_PIX_FMT_NVTEGRA=AV_PIX_FMT_VIDEOTOOLBOX -DAV_HWDEVICE_TYPE_NVTEGRA=AV_HWDEVICE_TYPE_VIDEOTOOLBOX -c "$f" -o "$OUT/render/$(basename "$f").o"
  done
  OWN="$OWN|platform/mac/video_mac.c.o" MOVIES="-L$FFMPEG/lib -lavcodec -lavutil"
else
  echo "no ffmpeg in $FFMPEG: the movies go through the decoder of the Mac, not through the code of the Switch"
fi
{ grep -vE "gpu/metal|$OWN" out/mac/objects.txt | sed 's#^#out/mac/#'; ls "$OUT"/render/*.o "$OUT"/deko/*.o; } > "$OUT/objects.txt"
SEEN="$(printf -- '-Wl,-U,___wrap_%s ' nvMapCreate nvMapClose nvAddressSpaceMap nvAddressSpaceMapFixed nvAddressSpaceUnmap nvGpuChannelAppendEntry nvioctlChannel_AllocGpfifoEx2 nvioctlChannel_KickoffPb) -Wl,-U,_dk_render_samples"
clang++ -target arm64-apple-macos15 $SEEN -o "$OUT/game.new" @"$OUT/objects.txt" out/shader/libgcn_recompiler.a "$SDK"/lib/libspirv-cross-{msl,glsl,core}.a $MOVIES \
  -framework AudioToolbox -framework CoreFoundation -framework VideoToolbox -framework CoreMedia -framework CoreVideo -framework CoreGraphics -framework ImageIO -framework Foundation 2> >(grep -v "ld: warning" >&2)
mv "$OUT/game.new" "$OUT/game"
echo "the stand is built"
