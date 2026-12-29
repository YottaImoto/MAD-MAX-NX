#!/usr/bin/env bash
set -euo pipefail

source "$(dirname "${BASH_SOURCE[0]}")/../game.sh"
cd "$ROOT"
BUILD="${1:-out/shaders}"
NAME="stand-$(basename "$BUILD")"
AT_ONCE="${AT_ONCE:-2}" PART="${2:-all}"
if [ -f "$BUILD/commits.txt" ]; then
  read -r COMMIT _ < "$BUILD/commits.txt"
  git diff --quiet "$COMMIT" -- base "$GAME_FOLDER/natives" || { echo "this folder holds other code than $BUILD, check out $COMMIT first"; exit 2; }
fi
SAVES="${SAVES:-$DATA/$CONTINUED}" ROOM="$DATA/$ROOM_SAVED"
for saves in "$SAVES" "$ROOM"; do
  [ -d "$saves" ] || { echo "no saves in $saves to continue, make them as docs/debugging.md says"; exit 2; }
done
for elf in "$BUILD"/*.elf; do
  [ ! -f "$elf" ] || python3 tools/stand/same_translator.py "$elf" "$BUILD/shaders.bin" "$BUILD/all.bin" || { echo "NO: do not put this build on the console"; exit 1; }
done
NEEDED="continue slow town movie stop whole boston" REST="turn long sizes own-sizes small plain scale measure"
BATCH="stay turn long ride sizes own-sizes flips city town measure movie slow whole small plain boston stop"
case "$PART" in
  batch) RUNS="$BATCH" ;;
  all) RUNS="$NEEDED $REST" ;;
  needed) RUNS="$NEEDED" ;;
  rest) RUNS="$REST" ;;
  quick) RUNS="whole" ;;
  changed) RUNS="$(git diff --name-only "${3:?the commit of the build before}" "${COMMIT:-HEAD}" | python3 tools/stand/verdict.py runs-for)" ;;
  *) RUNS="${*:2}" ;;
esac
echo "the runs: ${RUNS:-none, nothing the stand looks at has changed}"
[ -n "$RUNS" ] || exit 0
CODE="base $GAME_FOLDER/natives tools/stand :!tools/stand/check.sh :!tools/stand/verdict.py"
made_from() {
  git ls-files -s $CODE
  git diff -- $CODE
  cat "$BUILD/all.bin" "$BUILD/shaders.bin" | shasum
  ls -lT generated
}
MADE_FROM="$(made_from | shasum)"
if [ ! -f out/stand/game ] || [ "$(cat out/stand/made_from 2> /dev/null)" != "$MADE_FROM" ]; then
  tools/stand/build.sh "$BUILD"
  made_from | shasum > out/stand/made_from
fi
asked() {
  case "$1" in
    continue | slow) echo "continue 170 $BUILD/all.bin $1" ;;
    stay) echo "continue 330 $BUILD/all.bin continue" ;;
    town | movie | sizes) echo "$1 200 $BUILD/all.bin $1" ;;
    flips) echo "town 200 $BUILD/all.bin flips" ;;
    own-sizes) echo "sizes 200 $BUILD/all.bin sizes-own" ;;
    turn) echo "turn 330 $BUILD/all.bin turn" ;;
    boston) echo "boston 120 $BUILD/all.bin boston" ;;
    stop) echo "stop 60 $BUILD/all.bin stop" ;;
    whole) echo "$SCENARIO 150 $BUILD/all.bin $SCENARIO" ;;
    small) echo "$SCENARIO 150 none small" ;;
    plain) echo "$SCENARIO 150 $BUILD/all.bin switches" ;;
    long) echo "$LONG_SCENARIO 300 $BUILD/all.bin $LONG_SCENARIO" ;;
    scale) echo "measure 230 $BUILD/all.bin measure-sizes" ;;
    measure) echo "measure 330 $BUILD/all.bin measure" ;;
    city | ride) echo "measure 400 $BUILD/all.bin measure-$1" ;;
  esac
}
play() {
  local run="$1" folder="out/stand/runs/$1" scenario seconds library settings enough
  read -r scenario seconds library settings <<< "$(asked "$run")"
  settings="$GAME_FOLDER/scenarios/$settings.env"
  IFS=$'\n' read -r -d '' -a enough < <(python3 tools/stand/verdict.py stop-after "$run" "$GAME_FOLDER/scenarios/$scenario.stages") || true
  [ -z "${LASTS:-}" ] || seconds="$LASTS" enough=()
  rm -rf "$folder" "out/runs/$NAME-$run"
  mkdir -p "$folder/player"
  case "$run" in
    continue | slow | stay) cp -R "$SAVES" "$folder/player/save" ;;
    whole | small | plain | stop) cp -R "$ROOM" "$folder/player/save" ;;
  esac
  (
    set -a
    [ ! -f "$settings" ] || source "$settings"
    STAND_FOLDER="$folder" GAME_USER="$ROOT/$folder/player" STAND_SHADERS="$BUILD/shaders.bin" SHADER_LIBRARY="$library" INPUT="$(cat "$GAME_FOLDER/scenarios/$scenario.txt")" GPU_WATCH=0
    tools/mac/run.sh "$NAME-$run" --seconds "$seconds" ${enough[@]+"${enough[@]}"} -- out/stand/game generated/image.bin
  ) || echo "the run $run ended with $?"
}
together() {
  local at_once="$1"
  shift
  HEAVY_FREE_MIN=$((20 + 10 * at_once)) tools/mac/heavy.sh "run $GAME $NAME $*" xargs -n 1 -P "$at_once" bash -c 'play "$1"' play <<< "$*"
}
judge() {
  local run scenario seconds library settings judged=()
  for run in "$@"; do
    read -r scenario seconds library settings <<< "$(asked "$run")"
    judged+=("$run=$scenario=$settings")
  done
  python3 tools/stand/verdict.py "out/runs/$NAME" "$GAME_FOLDER/scenarios" "${judged[@]}"
}
tidy() {
  local run
  for run in "$@"; do rm -rf "out/stand/runs/$run" "out/runs/$NAME-$run/shots"; done
}
export BUILD NAME SAVES ROOM ROOT GAME_FOLDER SCENARIO LONG_SCENARIO
export -f asked play
play_all() {
  local pair=() run
  for run in "$@"; do
    pair+=("$run")
    [ "${#pair[@]}" -ge "$AT_ONCE" ] || continue
    together "${#pair[@]}" "${pair[@]}"
    pair=()
  done
  [ "${#pair[@]}" -eq 0 ] || together "${#pair[@]}" "${pair[@]}"
}
SECONDS=0
if [ "$PART" = all ]; then
  play_all $NEEDED
  echo "the runs no build goes out without:"
  judge $NEEDED || true
  play_all $REST
else
  play_all $RUNS
fi
echo "played in $((SECONDS / 60)) minutes with the waiting in the queue"
[ "$PART" != rest ] || RUNS="$NEEDED $RUNS"
judge $RUNS || { echo "the players and pictures of these runs are kept in out/stand/runs and out/runs to look for the reason"; exit 1; }
tidy $RUNS
