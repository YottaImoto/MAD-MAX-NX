#!/usr/bin/env bash
set -euo pipefail

source "$(dirname "${BASH_SOURCE[0]}")/../game.sh"
cd "$ROOT"
export CCACHE_DIR="${CCACHE_DIR:-$ROOT/../ccache}" CCACHE_MAXSIZE=6G CCACHE_BASEDIR="$ROOT" CCACHE_NOHASHDIR=1
source tools/mac/queues.sh
source tools/shaders/library.sh

build_queue "pack shaders $GAME"
mkdir -p out
build_library
prepare out/tools -S tools/shaders -DSDK="$SDK" -DLZ4="${LZ4:-$(brew --prefix lz4)}" -DRECOMPILER="$ROOT/out/shader/libgcn_recompiler.a" -DGAME_SHADERS="$GAME_FOLDER/natives/shaders.c"
build out/tools pack
EVERY="$GAME_FOLDER/scripts/every_shader.py"
STATES=out/shaders/states.xz
FORESEEN=out/shaders/foreseen
RECORDED="$USER_DATA/export"
mkdir -p "$FORESEEN"
if [ -f "$EVERY" ]; then
  [ -d "$PACKED" ] || PACKED="$DISC_DATA"
  RECORDED=out/shaders/recorded
  mkdir -p "$RECORDED"
  if [ ! -f "$STATES" ] || [ -n "$(find "$GAME_FOLDER/scripts" tools/shaders/states.py tools/psarc.py -name "*.py" -newer "$STATES")" ]; then
    nice -n 10 python3 "$EVERY" "$PACKED" "$STATES"
  fi
  if [ ! -f "$FORESEEN/done" ] || [ -n "$(find "$STATES" out/tools/foresee -newer "$FORESEEN/done")" ]; then
    rm -f "$FORESEEN/done"
    find "$FORESEEN" -name "*.rec" -delete
    nice -n 10 python3 tools/shaders/foresee.py "$STATES" "$PACKED" out/shaders/jobs.bin "$FORESEEN/levels.txt"
    nice -n 10 out/tools/foresee out/shaders/jobs.bin "$FORESEEN" "${PACKERS:-4}"
    rm out/shaders/jobs.bin
    touch "$FORESEEN/done"
  fi
else
  : > "$FORESEEN/levels.txt"
fi
PACKS=out/shaders
if [ -n "${UAM_FLAGS:-}" ]; then
  PACKS="out/shaders-$UAM_FLAGS"
  mkdir -p "$PACKS"
  ln -sfn ../shaders/cache "$PACKS/cache"
fi
nice -n 10 out/tools/pack "$PACKS" "${PACKERS:-4}" "$RECORDED" "$FORESEEN" "${SHADER_LEVELS:-}" "$GAME_FOLDER/shaders" whole
MET="${MET:-$ROOT/../shader-records/$GAME}"
if [ -d "$MET" ]; then
  nice -n 10 out/tools/met "$PACKS/all.bin" "$MET" "${PACKERS:-4}"
else
  echo "not checked against the states met in the game: no $MET"
fi
