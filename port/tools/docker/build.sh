#!/usr/bin/env bash
set -euo pipefail

WORK=/work
SELF=tools/docker/build.sh

if [ "${BASH_SOURCE[0]}" = "/src/$SELF" ]; then
  mkdir -p "$WORK/port"
  rsync -rlp --checksum --delete --exclude=__pycache__ /src/base /src/games /src/tools "$WORK/port/"
  exec bash "$WORK/port/$SELF" "$@"
fi

export HEAVY_LOCK_HELD=1 IN_BUILD_IMAGE=1 CCACHE_DISABLE=1 PYTHONDONTWRITEBYTECODE=1
export SDK=/opt/spirv-cross LZ4=/opt/lz4 CONFIGURE_ARGS=--no-werror
export PACKED="${PACKED:-}" DISC_DATA="${DISC_DATA:-}"
source "$(dirname "${BASH_SOURCE[0]}")/../game.sh"
cd "$ROOT"

LOGS=/out/logs
LOGS_NAME="${LOGS_NAME:-out/logs}"
SD=/out/sd
CARD="$SD/switch/$APP"
ICONS="$WORK/icons"

if [ -z "${JOBS:-}" ]; then
  JOBS="$(nproc)"
  [ "$JOBS" -ge 1 ] || JOBS=1
  COMPILE_JOBS=$(( $(awk '/^MemTotal/ {print $2}' /proc/meminfo) / 2000000 ))
  [ "$COMPILE_JOBS" -le "$JOBS" ] || COMPILE_JOBS="$JOBS"
  [ "$COMPILE_JOBS" -ge 1 ] || COMPILE_JOBS=1
else
  COMPILE_JOBS="$JOBS"
fi
export JOBS COMPILE_JOBS

STEPS=(program pack sounds shaders link movies)
declare -A TITLES=(
  [program]="Translating the code of the game and compiling it"
  [pack]="Packing the archives of the game"
  [sounds]="Decoding the background sounds of the game beforehand"
  [shaders]="Translating the shaders of the game, the longest step"
  [link]="Putting the program together"
  [movies]="Making the movies smaller"
)

give_back() { [ "$(stat -c %u /out)" = 0 ] || chown -R --reference=/out "$@"; }
count_files() { find "$1" -name "$2" 2> /dev/null | wc -l; }

counted() {
  case "$1" in
    program) grep -oE '^\[[0-9]+/[0-9]+\]' "$LOGS/program.log" | tail -n 1 | tr -d '[]' || true ;;
    pack) echo "$(count_files "$PACKED" '*.psarc.lz4b')/$(count_files "$DISC_DATA" '*.psarc')" ;;
    movies) echo "$(count_files "$PACKED/$MOVIES" "$MOVIE_FILES")/$(count_files "$DISC_DATA/$MOVIES" "$MOVIE_FILES")" ;;
  esac
}

progress() {
  local name="$1" spent="$2" at made="" shaders
  at="$(counted "$name")"
  if [ -n "$at" ] && [ "${at%/*}" -lt "${at#*/}" ]; then
    made=", $(( ${at%/*} * 100 / ${at#*/} ))%"
  elif [ "$name" = shaders ]; then
    shaders="$(count_files out/shaders/cache '*.dksh')"
    [ "$shaders" -eq 0 ] || made=", $shaders made"
  fi
  echo "[$STEP/${#STEPS[@]}] ${TITLES[$name]}$made, $(( spent / 60 )) min"
}

interrupted() {
  trap '' INT TERM
  if [ -n "${CHILD:-}" ]; then
    kill -TERM -- "-$CHILD" 2> /dev/null || true
    wait "$CHILD" 2> /dev/null || true
  fi
  printf '\nStopped. Run the same command again: it goes on from here.\n' >&2
  exit 130
}

attempt() {
  local name="$1" start=$SECONDS shown=-300 code=0
  setsid bash "$SELF" --step "$name" > "$LOGS/$name.log" 2>&1 &
  CHILD=$!
  while kill -0 "$CHILD" 2> /dev/null; do
    if [ -t 1 ]; then
      printf '\r\033[K%s' "$(progress "$name" $(( SECONDS - start )))"
    elif [ $(( SECONDS - start - shown )) -ge 300 ]; then
      progress "$name" $(( SECONDS - start ))
      shown=$(( SECONDS - start ))
    fi
    sleep 5 &
    wait $! || true
  done
  [ ! -t 1 ] || printf '\r\033[K'
  wait "$CHILD" || code=$?
  CHILD=""
  return "$code"
}

killed() { awk '/^oom_kill / {print $2}' /sys/fs/cgroup/memory.events 2> /dev/null || true; }

out_of_memory() {
  [ "$(killed)" != "$2" ] || grep -qE 'Killed|out of memory|Cannot allocate memory|terminated abruptly' "$LOGS/$1.log"
}

step() {
  local name="$1" start=$SECONDS before
  STEP=$(( STEP + 1 ))
  before="$(killed)"
  until attempt "$name"; do
    if out_of_memory "$name" "$before"; then
      if [ "$name" = program ] && [ "$COMPILE_JOBS" -gt 1 ]; then
        COMPILE_JOBS=$(( COMPILE_JOBS / 2 ))
        before="$(killed)"
        echo "The computer ran out of memory. Trying this step again, slower (COMPILE_JOBS=$COMPILE_JOBS)."
        continue
      elif [ "$name" = shaders ] && { [ "$JOBS" -gt 1 ] || [ "$COMPILE_JOBS" -gt 1 ]; }; then
        [ "$JOBS" -le 1 ] || JOBS=$(( JOBS / 2 ))
        [ "$COMPILE_JOBS" -le 1 ] || COMPILE_JOBS=$(( COMPILE_JOBS / 2 ))
        before="$(killed)"
        echo "The computer ran out of memory. Trying this step again, slower (JOBS=$JOBS, COMPILE_JOBS=$COMPILE_JOBS)."
        continue
      elif [ "$name" != program ] && [ "$JOBS" -gt 1 ]; then
        JOBS=$(( JOBS / 2 ))
        before="$(killed)"
        echo "The computer ran out of memory. Trying this step again, slower (JOBS=$JOBS)."
        continue
      fi
    fi
    tail -n 30 "$LOGS/$name.log" >&2
    printf '\nThis step failed: %s. The lines above are the end of its log, %s\n' "${TITLES[$name]}" "$LOGS_NAME/$name.log" >&2
    exit 1
  done
  echo "[$STEP/${#STEPS[@]}] ${TITLES[$name]}: done in $(( (SECONDS - start + 30) / 60 )) min"
}

prepare_folders() {
  local image
  mkdir -p "$DATA" "$PACKED" "$CARD" "$LOGS" "$ICONS/sce_sys"
  ln -sfn /opt/devkitpro "$WORK/sysroot"
  ln -sfn /opt/venv "$WORK/venv"
  image="$(sha256sum < tools/docker/Dockerfile)"
  if [ "$(cat "$WORK/image.sum" 2> /dev/null)" != "$image" ]; then
    rm -rf out/switch out/shader out/tools out/pack
    echo "$image" > "$WORK/image.sum"
  fi
}

use_clang() {
  export CC=clang CXX=clang++ CFLAGS=-fsigned-char CXXFLAGS="-stdlib=libc++ -fsigned-char" LDFLAGS=-stdlib=libc++
}

program() {
  use_clang
  JOBS="$COMPILE_JOBS" GENERATE=1 TRANSLATORS="$(( COMPILE_JOBS < 3 ? COMPILE_JOBS : 3 ))" bash tools/mac/build.sh switch
}

pack() {
  THREADS="$JOBS" bash tools/pack/pack_game.sh
}

sounds() {
  use_clang
  THREADS="$JOBS" bash tools/pack/ready_sounds.sh
}

shaders() {
  local edits="$GAME_FOLDER/scripts/smaller_textures.py"
  local zero_mips="$GAME_FOLDER/scripts/zero_skipped_mips.py"
  use_clang
  if [ "${KEEP_FULL_MIPS:-0}" = 1 ]; then
    rm -f generated/edits.bin
  else
    [ generated/edits.bin -nt "$edits" ] || python3 "$edits" --packed "$PACKED"
    if [ -f "$zero_mips" ] && [ ! -f "$WORK/zero-mips.done" ]; then
      python3 "$zero_mips" --packed "$PACKED" --out "$PACKED"
      touch "$WORK/zero-mips.done"
    fi
  fi
  local packers="$JOBS"
  JOBS="$COMPILE_JOBS" PACKERS="$packers" bash tools/shaders/pack.sh
}

link() {
  bash tools/switch/link.sh
  cp "out/switch/$APP.nro" "$CARD/"
  cp out/shaders/all.bin "$CARD/$APP-shaders.bin"
  cp "$DISC_DATA/sce_sys/$ICON" "$DISC_DATA/sce_sys/$RUSSIAN_ICON" "$ICONS/sce_sys/"
}

movies_left() {
  local skip="${MOVIE_SKIP:-}"
  comm -23 <(cd "$DISC_DATA/$MOVIES" && ls $MOVIE_FILES | sort) <(
    { cd "$PACKED/$MOVIES" && ls; for s in ${skip//,/ }; do echo "$s"; done; } | sort -u
  )
}

movies() {
  local share
  mkdir -p "$PACKED/$MOVIES"
  for share in 37 55 80; do
    [ -n "$(movies_left)" ] || return 0
    SHARE="$share" THREADS="$JOBS" bash tools/pack/movies.sh
  done
  [ -n "$(movies_left)" ] || return 0
  echo "these movies are not packed:"
  movies_left
  return 1
}

build_card() {
  local name
  DISC_DATA="$(python3 tools/docker/game_folder.py find /data)"
  PACKED="$CARD/game"
  prepare_folders
  STEP=0
  trap interrupted INT TERM
  for name in "${STEPS[@]}"; do
    step "$name"
  done
  rm -f "$PACKED/$MOVIES"/*.log "$PACKED/$MOVIES"/*.part
  give_back "$SD" "$LOGS"
}

build_icon() {
  [ -f /keys/prod.keys ] || { echo "There is no prod.keys in the folder you gave." >&2; exit 1; }
  [ -f "out/switch/$APP.nro" ] && [ -f "$ICONS/sce_sys/$ICON" ] || { echo "Build the game first, then its icon." >&2; exit 1; }
  mkdir -p "$SD"
  DISC_DATA="$ICONS" LOADER_FROM=/opt/nx-hbloader FORWARDER_PYTHON=/opt/venv/bin/python SWITCH_PROD_KEYS=/keys/prod.keys \
    bash tools/switch/forwarder.sh
  cp "out/nsp/$APP.nsp" "$SD/$TITLE.nsp"
  give_back "$SD/$TITLE.nsp"
}

case "${1:-}" in
  --step) "$2" ;;
  card) build_card ;;
  icon) build_icon ;;
  *) echo "build.sh card | icon" >&2; exit 2 ;;
esac
