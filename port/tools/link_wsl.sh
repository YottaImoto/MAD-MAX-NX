#!/usr/bin/env bash
set -euo pipefail

PORT="${PORT:-$(cd "$(dirname "$0")/.." && pwd)}"
WORK="${WORK:-/mnt/e/mad-max-nx-work}"
DUMP_DIR="${DUMP_DIR:-$(cd "$PORT/.." && pwd)/dump}"
OUT="$WORK/out/switch"
GEN="$WORK/generated"
SD_DIR="$WORK/sd/switch/mad-max-nx"

mkdir -p "$OUT/inside" "$SD_DIR"

echo "=== Staging romfs (image.bin + 5 PRX images + shaders.bin) ==="
cp -f "$GEN/image.bin" "$OUT/inside/image.bin"
for p in eff_ frag_ guif_ guix_ io_; do
  cp -f "$GEN/${p}image.bin" "$OUT/inside/${p}image.bin"
done
cp -f "$WORK/shader-pack-out/shaders.bin" "$OUT/inside/shaders.bin"
if [ -f "$PORT/games/madmax/assets/joycon_pack.bin" ]; then
  cp -f "$PORT/games/madmax/assets/joycon_pack.bin" "$OUT/inside/joycon_pack.bin"
fi

echo "=== Converting icon0.png -> icon.jpg (256x256) ==="
if [ ! -f "$OUT/icon.jpg" ]; then
  if command -v ffmpeg >/dev/null 2>&1; then
    ffmpeg -nostdin -v error -y -i "$DUMP_DIR/sce_sys/icon0.png" -vf scale=256:256 -pix_fmt yuvj420p -q:v 2 -frames:v 1 "$OUT/icon.jpg"
  else
    python3 -c "
from PIL import Image
im = Image.open('$DUMP_DIR/sce_sys/icon0.png').convert('RGB').resize((256,256))
im.save('$OUT/icon.jpg', 'JPEG', quality=90)
"
  fi
fi

echo "=== Linking mad-max-nx.elf & mad-max-nx.nro inside devkitpro/devkita64 ==="
docker run --rm -v "$OUT:/work" -w /work devkitpro/devkita64:latest bash -c '
set -e
export PATH=$DEVKITPRO/tools/bin:$DEVKITPRO/devkitA64/bin:$PATH
aarch64-none-elf-g++ -specs=$DEVKITPRO/libnx/switch.specs -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE @objects.txt -o mad-max-nx.elf \
  -Wl,--wrap=__libnx_exception_entry -Wl,--wrap=_sbrk_r -Wl,--wrap=svcBreak -Wl,--wrap=viOpenDisplay -Wl,--wrap=abort \
  -Wl,--wrap=nvGpuChannelGetErrorNotification -Wl,--wrap=nvGpuChannelAppendEntry -Wl,--wrap=nvioctlChannel_AllocGpfifoEx2 \
  -Wl,--wrap=nvioctlChannel_KickoffPb -Wl,--wrap=nvioctlChannel_Submit -Wl,--wrap=nvMapCreate -Wl,--wrap=nvMapClose \
  -Wl,--wrap=nvAddressSpaceMap -Wl,--wrap=nvAddressSpaceMapFixed -Wl,--wrap=nvAddressSpaceUnmap \
  -Wl,--wrap=_ZN2dk6detail10RaiseErrorE8DkResult -Wl,-Map,mad-max-nx.map \
  -L$DEVKITPRO/portlibs/switch/lib -L$DEVKITPRO/libnx/lib \
  -lavcodec -lswresample -lavutil -ldav1d -lz -ldeko3d -lnx -lm
nacptool --create "Mad Max" "YottaImoto" "0.1.0" mad-max-nx.nacp
elf2nro mad-max-nx.elf mad-max-nx.nro --icon=icon.jpg --nacp=mad-max-nx.nacp --romfsdir=inside
ls -lh mad-max-nx.elf mad-max-nx.nro
'

cp -f "$OUT/mad-max-nx.nro" "$SD_DIR/mad-max-nx.nro"
cp -f "$WORK/shader-pack-out/shaders.bin" "$SD_DIR/mad-max-nx-shaders.bin"
echo "=== Ready at $SD_DIR/mad-max-nx.nro ==="
