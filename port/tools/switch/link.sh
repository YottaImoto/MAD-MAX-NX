#!/usr/bin/env bash
set -euo pipefail

source "$(dirname "${BASH_SOURCE[0]}")/../game.sh"
source "$ROOT/tools/mac/queues.sh"
cd "$ROOT"
source tools/shaders/library.sh
source tools/switch/image.sh
build_queue "link $GAME"
library_is_new || { echo "the shader translator changed, run tools/mac/build.sh switch and tools/shaders/pack.sh" >&2; exit 1; }
python3 tools/switch/check_shaders.py
mkdir -p "$ROOT/out/switch/inside"
rm -f "$ROOT/out/switch/inside/edits.bin"
clone "$ROOT/generated/image.bin" "$ROOT/out/shaders/shaders.bin" "$ROOT/out/switch/inside/"
if [ -f "$ROOT/generated/edits.bin" ]; then
  clone "$ROOT/generated/edits.bin" "$ROOT/out/switch/inside/"
else
  echo "no generated/edits.bin: the game will read its archives as they are. The scripts in $GAME_FOLDER/scripts make it, see docs/porting.md" >&2
fi
ORDER=""
if [ -f "$GAME_FOLDER/config/order.txt" ]; then
  {
    echo ".text : {"
    echo "KEEP(*(.crt0))"
    sed 's/.*/*(.text.& .text.hot.& .text.unlikely.&)/' "$GAME_FOLDER/config/order.txt"
    echo "}"
  } > "$ROOT/out/switch/order.ld"
  ORDER="-Wl,--section-ordering-file=order.ld"
fi
cd "$ROOT/out/switch"
case "$(uname)" in
  Darwin) sips -s format jpeg -s formatOptions 90 -z 256 256 "$DISC_DATA/sce_sys/$ICON" --out icon.jpg > /dev/null ;;
  *) ffmpeg -nostdin -v error -y -i "$DISC_DATA/sce_sys/$ICON" -vf scale=256:256 -pix_fmt yuvj420p -q:v 2 -frames:v 1 icon.jpg ;;
esac
export APP TITLE AUTHOR VERSION ORDER
in_switch_image "$PWD" bash -c '
set -e
export PATH=$DEVKITPRO/tools/bin:$DEVKITPRO/devkitA64/bin:$PATH
aarch64-none-elf-g++ -specs=$DEVKITPRO/libnx/switch.specs -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE @objects.txt -o "$APP.elf" \
  $ORDER \
  -Wl,--wrap=__libnx_exception_entry -Wl,--wrap=_sbrk_r -Wl,--wrap=svcBreak -Wl,--wrap=viOpenDisplay -Wl,--wrap=abort -Wl,--wrap=nvGpuChannelGetErrorNotification -Wl,--wrap=nvGpuChannelAppendEntry -Wl,--wrap=nvioctlChannel_AllocGpfifoEx2 -Wl,--wrap=nvioctlChannel_KickoffPb -Wl,--wrap=nvioctlChannel_Submit -Wl,--wrap=nvMapCreate -Wl,--wrap=nvMapClose -Wl,--wrap=nvAddressSpaceMap -Wl,--wrap=nvAddressSpaceMapFixed -Wl,--wrap=nvAddressSpaceUnmap -Wl,--wrap=_ZN2dk6detail10RaiseErrorE8DkResult -Wl,-Map,"$APP.map" -L$DEVKITPRO/portlibs/switch/lib -L$DEVKITPRO/libnx/lib -lavcodec -lswresample -lavutil -ldav1d -lz -ldeko3d -lnx -lm
if aarch64-none-elf-objdump -d "$APP.elf" | grep -E "\b(tpidr_el0|cntvct_el0)\b" | head -5 | grep .; then
  echo "the Switch closes these registers to programs"
  exit 1
fi
nacptool --create "$TITLE" "$AUTHOR" "$VERSION" "$APP.nacp"
elf2nro "$APP.elf" "$APP.nro" --icon=icon.jpg --nacp="$APP.nacp" --romfsdir=inside
'
ls -la "$APP.nro"
