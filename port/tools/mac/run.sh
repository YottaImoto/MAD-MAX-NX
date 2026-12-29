#!/usr/bin/env bash
set -euo pipefail

source "$(dirname "${BASH_SOURCE[0]}")/../game.sh"
source "$ROOT/tools/mac/queues.sh"
SHORT_MOST=20
seconds=""
before=""
for word in "$@"; do
  [ "$word" != "--" ] || break
  case "$word" in --seconds=*) seconds="${word#*=}" ;; esac
  [ "$before" != "--seconds" ] || seconds="$word"
  before="$word"
done
if [ -n "${SHORT:-}" ] && awk -v asked="${seconds:-$((SHORT_MOST + 1))}" -v most="$SHORT_MOST" 'BEGIN { exit !(asked + 0 <= most) }'; then
  short_run_queue "short run $GAME ${1:?name}"
else
  [ -z "${SHORT:-}" ] || echo "SHORT=1 is for runs with --seconds up to $SHORT_MOST, this one waits in the common order" >&2
  run_queue "run $GAME ${1:?name}"
fi
if [ -n "${TIMED:-}" ]; then
  mkdir -p "$ROOT/../locks/still"
  echo "timed run $GAME $1 (${ROOT##*/})" > "$ROOT/../locks/still/$$"
fi
cd "$ROOT"
[ -d "$PACKED" ] || PACKED="$DISC_DATA"
export GAME_DATA="${GAME_DATA:-$PACKED}" GAME_USER="${GAME_USER:-$USER_DATA}"
[[ " $* " == *" -- "* ]] || set -- "$@" -- "out/mac/$GAME" generated/image.bin
nice -n 5 python3 tools/mac/run_guard.py "$@"
