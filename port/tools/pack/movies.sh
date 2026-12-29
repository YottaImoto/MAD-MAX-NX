#!/usr/bin/env bash
set -euo pipefail

source "$(dirname "${BASH_SOURCE[0]}")/../game.sh"
FROM="$DISC_DATA/$MOVIES"
TO="$PACKED/$MOVIES"
SHARE="${SHARE:-37}"
MOVIE_RES="${MOVIE_RES:-}"
MOVIE_FPS="${MOVIE_FPS:-}"
MOVIE_SKIP="${MOVIE_SKIP:-}"
MOVIE_ENCODER="${MOVIE_ENCODER:-auto}"
LEAST="0.96"
LOOK_AT=2400
if [ "$MOVIE_ENCODER" = auto ]; then
  if [ "$(uname)" = Darwin ]; then
    MOVIE_ENCODER=videotoolbox
  elif command -v nvidia-smi > /dev/null 2>&1 && ffmpeg -hide_banner -encoders 2> /dev/null | grep -q ' h264_nvenc '; then
    MOVIE_ENCODER=nvenc
  elif [ -e /dev/dri/renderD128 ] && ffmpeg -hide_banner -encoders 2> /dev/null | grep -q ' h264_vaapi '; then
    MOVIE_ENCODER=vaapi
  else
    MOVIE_ENCODER=x264
  fi
fi
case "$MOVIE_ENCODER" in
  videotoolbox) DECODE="-hwaccel videotoolbox" ENCODE="h264_videotoolbox" ;;
  nvenc) DECODE="" ENCODE="h264_nvenc -preset p4 -rc vbr -bf 0" ;;
  vaapi) DECODE="-vaapi_device /dev/dri/renderD128" ENCODE="h264_vaapi -bf 0" ;;
  x264) DECODE="" ENCODE="libx264 -preset veryfast -threads ${THREADS:-4} -x264-params scenecut=0:weightp=0" ;;
  *) echo "Unknown MOVIE_ENCODER=$MOVIE_ENCODER (use auto, x264, nvenc, vaapi, videotoolbox)" >&2; exit 2 ;;
esac

size() { wc -c < "$1" | tr -d ' '; }
frames() { ffprobe -v error -f h264 -count_packets -show_entries stream=nb_read_packets -of csv=p=0 "$1" | head -1 | tr -d ','; }
about() { ffprobe -v error -f h264 -show_entries "stream=$2" -of csv=p=0 "$1" | head -1 | tr -d ','; }

source_meta() {
  local from="$1" cache="$TO/.meta-$2"
  if [ ! -f "$cache" ]; then
    printf '%s %s %s\n' "$(frames "$from")" "$(about "$from" r_frame_rate)" "$(about "$from" level)" > "$cache.part"
    mv "$cache.part" "$cache"
  fi
  cat "$cache"
}

filters_for() {
  local rate="$1" parts=()
  if [ -n "$MOVIE_FPS" ]; then
    parts+=("fps=$MOVIE_FPS" "fps=$rate")
  fi
  if [ -n "$MOVIE_RES" ]; then
    parts+=("scale=-2:$MOVIE_RES")
  fi
  local IFS=,
  echo "${parts[*]:-}"
}

skipped() {
  local target="$1" item
  for item in ${MOVIE_SKIP//,/ }; do
    [ "$item" = "$target" ] && return 0
  done
  return 1
}

likeness() {
  local first=$(($3 / 2 < LOOK_AT ? $3 / 2 : LOOK_AT))
  local pick="select='between(n,$first,$((first + 60)))'"
  local ref_vf="${4:-}"
  local ref_chain="[1:v]"
  [ -z "$ref_vf" ] || ref_chain="[1:v]${ref_vf},"
  local ldec="$DECODE"
  [ "$MOVIE_ENCODER" != vaapi ] || ldec=""
  ffmpeg -nostdin -v info $ldec -r 60 -f h264 -i "$1" $ldec -r 60 -f h264 -i "$2" \
    -lavfi "[0:v]${pick}[x];${ref_chain}${pick}[y];[x][y]ssim" -frames:v 60 -f null - 2>&1 | grep -oE "All:[0-9.]+" | tail -1 | cut -d: -f2
}

encode() {
  local from="$FROM/$1" to="$TO/$1" before after like ticks speed level bits vf vf_args=()
  if skipped "$1"; then
    echo "SKIPPED $1"
    return 0
  fi
  source "$ROOT/tools/mac/queues.sh"
  build_queue "movie $GAME $1"
  read -r before ticks level < <(source_meta "$from" "$1")
  speed="${ticks%/*}/$((${ticks#*/} * 2))"
  bits="$(echo "$(size "$from") * 8 * $SHARE * ($speed) / 100 / $before" | bc)"
  vf="$(filters_for "$speed")"
  if [ "$MOVIE_ENCODER" = vaapi ]; then
    vf="${vf:+$vf,}format=nv12,hwupload"
  fi
  [ -z "$vf" ] || vf_args=(-vf "$vf")
  nice -n 10 ffmpeg -nostdin -v error -y $DECODE -r "$speed" -f h264 -i "$from" ${vf_args[@]+"${vf_args[@]}"} -fps_mode passthrough -frames:v "$before" \
    -c:v $ENCODE -b:v "$bits" -profile:v high -g 1000000 -bf 0 \
    -bsf:v "h264_metadata=tick_rate=$ticks:level=$level" -f h264 "$to.part" 2> "$to.log"
  after="$(frames "$to.part")"
  like="$(likeness "$to.part" "$from" "$before" "$(filters_for 60)")"
  if [ "$before" != "$after" ] || [ "$(echo "$like < $LEAST" | bc)" = 1 ]; then
    echo "REFUSED $1: $before frames became $after, likeness $like"
    return 1
  fi
  mv "$to.part" "$to"
  rm -f "$to.log" "$TO/.meta-$1"
  echo "$1: $before frames at $speed, level $level, $(($(size "$from") >> 20)) -> $(($(size "$to") >> 20)) MB, likeness $like"
}

[ -n "$(find "$FROM" -name "$MOVIE_FILES" -print -quit 2> /dev/null)" ] || { echo "NOT STARTED: no movies in $FROM, put the whole disc there to pack them again"; exit 1; }
mkdir -p "$TO"
if [ "${1:-}" = --one ]; then
  encode "$2"
  exit
fi
[ $# -gt 0 ] || set -- $(cd "$FROM" && ls $MOVIE_FILES)
if [ -z "${MOVIE_JOBS:-}" ]; then
  if [ "$(uname)" = Darwin ]; then
    MOVIE_JOBS=1
  else
    MOVIE_JOBS=$(( (${THREADS:-4} + 2) / 4 ))
    [ "$MOVIE_JOBS" -ge 1 ] || MOVIE_JOBS=1
    [ "$MOVIE_JOBS" -le 3 ] || MOVIE_JOBS=3
  fi
fi
if [ "$MOVIE_JOBS" -le 1 ]; then
  for name in "$@"; do
    [ -e "$TO/$name" ] || "${BASH_SOURCE[0]}" --one "$name" || true
  done
else
  if [ -z "${HEAVY_LOCK_HELD:-}" ]; then
    source "$ROOT/tools/mac/queues.sh"
    build_queue "movies $GAME"
    export HEAVY_LOCK_HELD=1
  fi
  PER_JOB=$(( ${THREADS:-4} / MOVIE_JOBS ))
  [ "$PER_JOB" -ge 1 ] || PER_JOB=1
  pids=()
  seen=()
  cleanup() {
    for pid in ${pids[@]+"${pids[@]}"}; do
      kill "$pid" 2> /dev/null || true
    done
    exit 130
  }
  trap cleanup INT TERM
  for name in "$@"; do
    [ ! -e "$TO/$name" ] || continue
    dup=0
    for prev in ${seen[@]+"${seen[@]}"}; do
      if [ "$prev" = "$name" ]; then dup=1; break; fi
    done
    [ "$dup" = 0 ] || continue
    seen+=("$name")
    THREADS="$PER_JOB" "${BASH_SOURCE[0]}" --one "$name" &
    pids+=("$!")
    if [ "${#pids[@]}" -ge "$MOVIE_JOBS" ]; then
      wait "${pids[0]}" || true
      pids=("${pids[@]:1}")
    fi
  done
  for pid in ${pids[@]+"${pids[@]}"}; do
    wait "$pid" || true
  done
  trap - INT TERM
fi
echo "movies are done"
