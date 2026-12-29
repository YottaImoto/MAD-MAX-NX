HEAVY_LOCK_DIR="${HEAVY_LOCK_DIR:-$LOCKS/heavy.lock}"
HEAVY_QUEUE_DIR="${HEAVY_QUEUE_DIR:-$LOCKS/heavy.queue}"
HEAVY_TOOLS="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
HEAVY_ROOT="$(dirname "$HEAVY_LOCK_DIR")"
case "$(basename "$HEAVY_LOCK_DIR")" in
  heavy.lock) HEAVY_OTHER="$HEAVY_ROOT/build.lock" ;;
  build.lock) HEAVY_OTHER="$HEAVY_ROOT/heavy.lock" ;;
  *) HEAVY_OTHER="" ;;
esac

heavy_first_in_queue() {
  local ticket
  for ticket in $(ls "$1" 2>/dev/null | sort); do
    if kill -0 "${ticket##*-}" 2> /dev/null; then
      [ "$ticket" = "$2" ]
      return
    fi
    rm -f "$1/$ticket"
  done
  return 1
}

heavy_dead() {
  local pid watch
  pid="$(sed -n 's/^pid //p' "$1/owner" 2> /dev/null || true)"
  watch="$(sed -n 's/^watch //p' "$1/owner" 2> /dev/null || true)"
  [ -n "$pid" ] && ! kill -0 "$pid" 2> /dev/null && ! kill -0 "${watch:-$pid}" 2> /dev/null
}

heavy_mine() {
  local label pid=""
  { read -r label && read -r pid; } 2> /dev/null < "$1/owner" || true
  [ "$pid" = "pid $$" ]
}

heavy_owe() {
  local ticket owed=""
  for ticket in $(ls "$HEAVY_QUEUE_DIR" 2> /dev/null | sort); do
    case "$ticket" in 00*) continue ;; esac
    kill -0 "${ticket##*-}" 2> /dev/null || continue
    owed="$ticket"
    break
  done
  printf '%s\n' "$owed" > "$HEAVY_ROOT/short.owed.$$"
  mv -f "$HEAVY_ROOT/short.owed.$$" "$HEAVY_ROOT/short.owed"
}

heavy_owed() {
  local ticket=""
  read -r ticket 2> /dev/null < "$HEAVY_ROOT/short.owed" || true
  [ -n "$ticket" ] && [ -e "$HEAVY_QUEUE_DIR/$ticket" ] && kill -0 "${ticket##*-}" 2> /dev/null
}

heavy_unlock() {
  if [ -n "${HEAVY_SHORT:-}" ] && heavy_mine "$HEAVY_LOCK_DIR"; then heavy_owe; fi
  if heavy_mine "$HEAVY_LOCK_DIR" && [ -f "$HEAVY_LOCK_DIR/stall" ]; then cat "$HEAVY_LOCK_DIR/stall" >&2; fi
  kill "$HEAVY_WATCH" 2> /dev/null || true
  while heavy_mine "$HEAVY_LOCK_DIR" && kill -0 "$HEAVY_WATCH" 2> /dev/null; do sleep 0.1 || true; done
  heavy_release
  rm -f "$HEAVY_QUEUE_DIR/"*"-$$" "$HEAVY_ROOT/solo.queue/"*"-$$"
}

heavy_short_of() {
  local swap free
  case "$1" in "hold "*) return 1 ;; esac
  swap="$(LC_ALL=C sysctl -n vm.swapusage | awk '{for (i = 1; i < NF; ++i) if ($i == "used") printf "%d", $(i + 2)}')"
  free="$(memory_pressure -Q | awk '/percentage/ {printf "%d", $NF}')"
  [ "$swap" -gt "${HEAVY_SWAP_MAX_MB:-8192}" ] || [ "$free" -lt "${HEAVY_FREE_MIN:-25}" ] || return 1
  echo "swap $swap MB used (limit ${HEAVY_SWAP_MAX_MB:-8192}), $free % of memory free (least ${HEAVY_FREE_MIN:-25})"
}

heavy_room() {
  local short announced="" until=$((SECONDS + ${HEAVY_ROOM_SECONDS:-1200}))
  while short="$(heavy_short_of "$1")"; do
    if [ "$SECONDS" -ge "$until" ]; then
      echo "NOT STARTED \"$1\": $short for $((${HEAVY_ROOM_SECONDS:-1200} / 60)) minutes; tell the managing session that the Mac has no memory for heavy work until it is freed or restarted" >&2
      return 1
    fi
    [ -n "$announced" ] || echo "waiting for memory: $short" >&2
    announced=1
    sleep 5
  done
}

heavy_release() {
  if heavy_mine "$HEAVY_LOCK_DIR"; then rm -rf "$HEAVY_LOCK_DIR"; fi
  if heavy_mine "$HEAVY_ROOT/solo.lock"; then rm -rf "$HEAVY_ROOT/solo.lock"; fi
}

heavy_alone() {
  case "$1" in "hold "*) return 1 ;; esac
  [ -n "$HEAVY_OTHER" ] && [ -e "$HEAVY_ROOT/one_at_a_time" ]
}

heavy_other_runs() {
  [ -n "$HEAVY_OTHER" ] && [ -d "$HEAVY_OTHER" ] && [ ! -e "$HEAVY_OTHER/waiting" ] && ! heavy_dead "$HEAVY_OTHER" || return 1
  case "$(head -1 "$HEAVY_OTHER/owner" 2> /dev/null)" in "hold "*) return 1 ;; esac
}

heavy_take() {
  local lock="$1" queue="$2" ticket="$3" label="$4" announced="" short=""
  [ "$lock" != "$HEAVY_LOCK_DIR" ] || short="${HEAVY_SHORT:-}"
  mkdir -p "$queue"
  printf '%s\n' "$label" > "$queue/$ticket"
  while :; do
    if [ -n "$short" ] && heavy_owed; then
      rm -f "$queue/$ticket"
    elif [ -n "$short" ] && [ ! -e "$queue/$ticket" ]; then
      printf '%s\n' "$label" > "$queue/$ticket"
    fi
    if heavy_first_in_queue "$queue" "$ticket"; then
      if mkdir "$lock" 2> /dev/null; then
        if [ -z "$short" ] || ! heavy_owed; then break; fi
        rmdir "$lock"
        continue
      fi
      if heavy_dead "$lock"; then
        rm -rf "$lock"
        continue
      fi
    fi
    if [ "$lock" = "$HEAVY_ROOT/solo.lock" ] && ! heavy_alone "$label"; then
      rm -f "$queue/$ticket"
      return 0
    fi
    if [ -z "$announced" ]; then
      echo "waiting for the $(basename "$lock" .lock) lock: $(head -1 "$lock/owner" 2> /dev/null || echo "the queue")" >&2
      announced=1
    fi
    sleep 2
  done
  printf '%s\npid %s\nsince %s\n' "$label" "$$" "$(date '+%m-%d %H:%M')" > "$lock/owner"
  rm -f "$queue/$ticket"
  [ -z "$short" ] || heavy_owe
}

heavy_enter() {
  local ticket
  heavy_room "$1" || exit 75
  ticket="$(perl -MTime::HiRes=time -e 'printf "%019.0f", time * 1e9')-$$"
  if [ -n "${HEAVY_SHORT:-}" ]; then
    ticket="00$ticket"
  else
    case " $1 " in *" port "*) ticket="0$ticket" ;; *) ticket="1$ticket" ;; esac
  fi
  heavy_take "$HEAVY_LOCK_DIR" "$HEAVY_QUEUE_DIR" "$ticket" "$1"
  if heavy_alone "$1"; then
    touch "$HEAVY_LOCK_DIR/waiting"
    heavy_take "$HEAVY_ROOT/solo.lock" "$HEAVY_ROOT/solo.queue" "$ticket" "$1"
    while heavy_alone "$1" && heavy_other_runs; do sleep 2; done
    rm -f "$HEAVY_LOCK_DIR/waiting"
  fi
  HEAVY_JOB="$ticket"
}

heavy_lock() {
  [ -n "${HEAVY_LOCK_HELD:-}" ] && return 0
  HEAVY_WATCH=""
  trap heavy_unlock EXIT
  heavy_enter "$1"
  while heavy_short_of "$1" > /dev/null; do
    heavy_release
    heavy_enter "$1"
  done
  export HEAVY_LOCK_HELD=1 HEAVY_JOB PATH="$HEAVY_TOOLS/heavy_docker:$PATH"
  HEAVY_WATCH="$(python3 "$HEAVY_TOOLS/heavy_watch.py" "$$" "$HEAVY_LOCK_DIR" "$HEAVY_JOB" "$1" < /dev/null)"
  echo "watch $HEAVY_WATCH" >> "$HEAVY_LOCK_DIR/owner"
}
