#!/usr/bin/env bash
set -euo pipefail

source "$(dirname "${BASH_SOURCE[0]}")/../game.sh"
TARGET="${1:-mac}"
shift || true
cd "$ROOT"
export CCACHE_DIR="${CCACHE_DIR:-$ROOT/../ccache}" CCACHE_MAXSIZE=6G CCACHE_BASEDIR="$ROOT" CCACHE_NOHASHDIR=1
source tools/mac/queues.sh
SMALL=40
start="$(date +%s)"
translate() {
  nice -n 10 ../venv/bin/python base/recomp/generate.py "$DISC_DATA/eboot.bin" generated \
    --replaced "$GAME_FOLDER/config/replaced.txt" --idle "$GAME_FOLDER/config/idle.txt" --patches "$GAME_FOLDER/config/patches.txt" --ordered "$GAME_FOLDER/config/ordered.txt" --plain "$GAME_FOLDER/config/plain.txt" --marks "$GAME_FOLDER/config/marks.txt" --natives "$GAME_FOLDER/natives" --jobs "${TRANSLATORS:-3}" "$@"
}
KEPT="--kept ../translations"
if [ "${GENERATE:-}" = fresh ]; then
  build_queue "translate and build $GAME $TARGET"
  translate
elif [ -n "${GENERATE:-}" ] && ! translate $KEPT --only-kept; then
  build_queue "translate and build $GAME $TARGET"
  translate $KEPT
fi
python3 tools/configure.py "$TARGET" ${CONFIGURE_ARGS:-}
steps="$(ninja -C "out/$TARGET" -n "$@" | grep -c '^\[' || true)"
source tools/shaders/library.sh
library_is_new || steps="$((steps + SMALL + 1))"
if [ "$steps" -gt "$SMALL" ]; then
  build_queue "build $GAME $TARGET"
  jobs="${JOBS:-5}"
else
  [ "$steps" -eq 0 ] || small_queue "small build $GAME $TARGET"
  jobs=2
fi
begun="$(date +%s)"
library_is_new || JOBS="$jobs" build_library
nice -n 10 ninja -C "out/$TARGET" -j "$jobs" "$@"
spent=$(($(date +%s) - begun))
echo "build $TARGET: $steps steps, $spent s, $((begun - start)) s before it"
python3 tools/build_times.py "$TARGET" "$steps" "$jobs" "$spent"
