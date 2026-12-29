#!/usr/bin/env bash
set -euo pipefail

source "$(dirname "${BASH_SOURCE[0]}")/../game.sh"
cd "$ROOT"
export CCACHE_DIR="${CCACHE_DIR:-$ROOT/../ccache}" CCACHE_MAXSIZE=6G CCACHE_BASEDIR="$ROOT" CCACHE_NOHASHDIR=1
source tools/mac/queues.sh
source tools/shaders/library.sh

SMAA=base/third_party/smaa/SMAA.hlsl
small_queue "stretch shaders"
prepare out/tools -S tools/shaders -DSDK="$SDK" -DLZ4="$(brew --prefix lz4)" -DRECOMPILER="$ROOT/out/shader/libgcn_recompiler.a" -DGAME_SHADERS="$GAME_FOLDER/natives/shaders.c"
build out/tools stretch

shaders() {
  local from="base/gpu/$1" to="base/gpu/$1/generated" work="out/$1"
  shift
  mkdir -p "$to" "$work"
  for name in "$@"; do sed -e "/^#include \"SMAA.hlsl\"/{r $SMAA" -e "d;}" "$from/$name" > "$work/$name"; done
  out/tools/stretch "$to/switch.h" $(printf "$work/%s " "$@")
  {
    echo "#pragma once"
    for name in "$@"; do
      { head -1 "$work/$name"; cat base/gpu/stretch/halves.glsl; tail -n +2 "$work/$name"; } > "$work/mac.$name"
      "$SDK/bin/glslangValidator" -V --quiet -S "${name#*.}" "$work/mac.$name" -o "$work/$name.spv"
      printf '\nconstexpr char %s_text[] = R"metal(' "${name%.*}"
      "$SDK/bin/spirv-cross" "$work/$name.spv" --msl --msl-version 20300 --msl-decoration-binding
      echo ')metal";'
    done
  } > "$to/mac.h"
  echo "the shaders are in $to"
}
shaders stretch screen.vert easu.frag rcas.frag mako.frag signs.frag
shaders smooth edges.frag weights.frag blend.frag
