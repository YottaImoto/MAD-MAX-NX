queue() {
  HEAVY_LOCK_DIR="$1/$2.lock"
  HEAVY_QUEUE_DIR="$1/$2.queue"
  source "$ROOT/tools/mac/heavy_lock.sh"
  heavy_lock "$3 (${ROOT##*/})"
}

run_queue() {
  HEAVY_FREE_MIN="${RUN_FREE_MIN:-30}"
  queue "$LOCKS" heavy "$1"
}
short_run_queue() {
  HEAVY_SHORT=1
  run_queue "$1"
}
build_queue() {
  [ -z "${HEAVY_LOCK_HELD:-}" ] || return 0
  queue "$LOCKS" build "$1"
}
small_queue() { queue "$ROOT/../locks" small "$1"; }
