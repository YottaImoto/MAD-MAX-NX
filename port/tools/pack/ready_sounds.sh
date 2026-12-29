#!/usr/bin/env bash
set -euo pipefail

source "$(dirname "${BASH_SOURCE[0]}")/../game.sh"
SOUNDS="$GAME_FOLDER/scripts/background_sounds.py" READY="$PACKED/ready-sounds.bin"
MAKER="$ROOT/out/pack/ready_sounds"
THREADS="${THREADS:-4}"
C_COMPILER="${CC:-clang} -O2 -w -ffp-contract=off ${CFLAGS:-}" CXX_COMPILER="${CXX:-clang++} -std=c++20 -O2 ${CXXFLAGS:-}"
[ -f "$SOUNDS" ] || exit 0
[ ! -e "$READY" ] || { echo "$READY is already there"; exit 0; }
source "$ROOT/tools/mac/queues.sh"
mkdir -p "$ROOT/out/pack/atrac9"
for file in "$ROOT"/base/third_party/atrac9/*.c; do
  $C_COMPILER -c "$file" -o "$ROOT/out/pack/atrac9/$(basename "$file" .c).o"
done
$CXX_COMPILER -I"$ROOT/base" "$ROOT/tools/pack/ready_sounds.cpp" "$ROOT"/out/pack/atrac9/*.o ${LDFLAGS:-} -o "$MAKER"
run_queue "ready sounds $GAME"
python3 "$SOUNDS" --packed "$PACKED" | nice -n 10 "$MAKER" "$READY.part" "$THREADS"
mv "$READY.part" "$READY"
ls -la "$READY"
