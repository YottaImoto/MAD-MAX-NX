#!/usr/bin/env bash
set -euo pipefail

source "$(dirname "${BASH_SOURCE[0]}")/../game.sh"
HEAVY_FREE_MIN="${QUIET_FREE_MIN:-40}" HEAVY_SWAP_MAX_MB="${QUIET_SWAP_MAX_MB:-6144}"
source "$ROOT/tools/mac/heavy_lock.sh"
STILL="$ROOT/../locks/still"
PAUSE_LEAST=20

still_asked() {
  local ticket
  for ticket in $(ls "$STILL" 2> /dev/null); do
    if kill -0 "$ticket" 2> /dev/null; then
      cat "$STILL/$ticket"
      return
    fi
    rm -f "$STILL/$ticket"
  done
  return 1
}

why_wait() { still_asked || heavy_short_of quiet || true; }

export HEAVY_LOCK_HELD=1
set -m
taskpolicy -b "$@" &
JOB=$!
trap 'kill -TERM -- "-$JOB"; kill -CONT -- "-$JOB"; exit 143' INT TERM
paused=""
while kill -0 "$JOB" 2> /dev/null; do
  why="$(why_wait)"
  if [ -n "$why" ] && [ -z "$paused" ]; then
    kill -STOP -- "-$JOB"
    paused=1
    echo "$(date '+%H:%M:%S') paused: $why" >&2
    sleep "$PAUSE_LEAST" &
    wait $! || true
  elif [ -z "$why" ] && [ -n "$paused" ]; then
    kill -CONT -- "-$JOB"
    paused=""
    echo "$(date '+%H:%M:%S') goes on" >&2
  fi
  sleep 2
done
wait "$JOB"
