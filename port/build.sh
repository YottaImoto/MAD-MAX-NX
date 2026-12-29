#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
IMAGE=tlou-nx-build
WORK=tlou-nx-work
CHECKER=python:3.12-alpine

stop() {
  echo >&2
  printf '%s\n' "$@" >&2
  exit 1
}

usage() {
  cat >&2 <<'USAGE'
Builds The Last of Us Remastered for the Switch from your own copy of the game.

  ./build.sh "/path/to/your game" ["/path/for/the result"]

The first folder holds the files of your game, CUSA00557 with update 1.11
(docs/building.md, "Your game files"). Without a second folder the result goes to out/ here.
If the build stops, run the same command again: it goes on from where it was.

After it, if you want an icon on the HOME menu, with the keys of your own console:

  ./build.sh --icon "/path/to/prod.keys" ["/path/for/the result"]
USAGE
  exit 2
}

result_folder() {
  mkdir -p "$1" || stop "Could not make the folder for the result: $1"
  OUT="$(cd "$1" && pwd -P)"
}

check_docker() {
  local answer
  case "$(uname -s)" in
    MINGW* | MSYS* | CYGWIN*) stop "On Windows use build.ps1 in PowerShell (docs/building.md, \"Build\")." ;;
  esac
  command -v docker > /dev/null || stop "Docker is not installed. Install it, start it and run this command again:" \
    "  https://docs.docker.com/get-started/get-docker/"
  if ! answer="$(docker version 2>&1 > /dev/null)"; then
    case "$answer" in
      *"permission denied"*) stop "Your user is not allowed to use Docker. Run this, then log out and in again:" \
        "  sudo usermod -aG docker $USER" ;;
      *) stop "Docker is installed but not running. Start it and run this command again." "Docker said: $answer" ;;
    esac
  fi
}

image_ready() { docker image inspect "$IMAGE" > /dev/null 2>&1; }
free_kb() { df -Pk "$1" | awk 'NR == 2 {print $4}'; }
disk() { df -Pk "$1" | awk 'NR == 2 {print $1}'; }

folders() {
  FOLDERS=(--security-opt label=disable --mount "type=bind,source=$ROOT,target=/src,readonly"
    --mount "type=bind,source=$OUT,target=/out" --mount "type=volume,source=$WORK,target=/work")
}

check_game() {
  local docker_folder same=0 ready=1 code=0
  docker_folder="$(docker info -f '{{.DockerRootDir}}')"
  [ -d "$docker_folder" ] || docker_folder="$HOME"
  [ "$(disk "$docker_folder")" != "$(disk "$OUT")" ] || same=1
  image_ready || ready=0
  echo "Checking your game files and the free space..."
  docker image inspect "$CHECKER" > /dev/null 2>&1 || docker pull -q "$CHECKER" > /dev/null ||
    stop "Could not download from Docker Hub. Check your internet connection and run the same command again."
  docker run --rm "${FOLDERS[@]}" -e PYTHONDONTWRITEBYTECODE=1 -e "DOCKER_FREE=$(( $(free_kb "$docker_folder") * 1024 ))" \
    -e "SAME_DISK=$same" -e "IMAGE_READY=$ready" \
    "$CHECKER" python3 /src/tools/docker/game_folder.py check /data /work /out || code=$?
  case "$code" in
    0) ;;
    125) stop "Docker could not open one of the folders:" "  $ROOT" "  $GAME" "  $OUT" \
      "In Docker Desktop, allow them in Settings > Resources > File sharing." ;;
    *) exit 1 ;;
  esac
}

build_image() {
  image_ready || echo "Preparing the build tools. This happens once and needs the internet."
  docker build -t "$IMAGE" "$ROOT/tools/docker" ||
    stop "Could not prepare the build tools. Check your internet connection and run the same command again:" \
      "it goes on from where it stopped."
}

build_card() {
  local window=() code=0
  [ -d "$1" ] || stop "There is no such folder: $1" "Write the whole path in quotes, for example \"/home/you/The Last of Us\"."
  GAME="$(cd "$1" && pwd -P)"
  result_folder "${2:-$ROOT/out}"
  check_docker
  [ ! -t 0 ] || [ ! -t 1 ] || window=(-it)
  if [ -n "$(docker ps -q --filter "name=^$IMAGE\$")" ]; then
    echo "A build is already running, here it is:"
    docker attach "$IMAGE"
    exit
  fi
  folders
  FOLDERS+=(--mount "type=bind,source=$GAME,target=/data,readonly")
  check_game
  build_image
  echo "Building. The first time takes hours. To stop, press Ctrl+C: the same command goes on later."
  docker run --rm --init --name "$IMAGE" ${window[@]+"${window[@]}"} "${FOLDERS[@]}" \
    -e JOBS -e KEEP_FULL_MIPS -e KEEP_SPEECH -e MOVIE_RES -e MOVIE_FPS -e MOVIE_SKIP -e MOVIE_ENCODER -e "LOGS_NAME=$OUT/logs" \
    "$IMAGE" card || code=$?
  [ "$code" = 0 ] || exit "$code"
  cat <<DONE

Ready. Copy this folder to the root of your SD card:
  $OUT/sd/switch
Then start the game (docs/building.md, "Install"). An icon on the HOME menu makes it faster:
  ./build.sh --icon "/path/to/prod.keys"
DONE
}

build_icon() {
  local keys
  [ -f "$1" ] || stop "There is no such file: $1" "Give the path to prod.keys, the keys of your own console."
  [ "$(basename "$1")" = prod.keys ] || stop "The file with the keys must have the name prod.keys."
  keys="$(cd "$(dirname "$1")" && pwd -P)"
  result_folder "${2:-$ROOT/out}"
  check_docker
  image_ready || stop "Build the game first, then its icon."
  folders
  docker run --rm --init "${FOLDERS[@]}" --mount "type=bind,source=$keys,target=/keys,readonly" "$IMAGE" icon
  cat <<DONE

Ready. Install the .nsp file from this folder on your Switch:
  $OUT/sd
Never give this file or your keys to anyone.
DONE
}

case "${1:-}" in
  --icon) [ $# -ge 2 ] && [ $# -le 3 ] || usage; build_icon "${@:2}" ;;
  "" | -*) usage ;;
  *) [ $# -le 2 ] || usage; build_card "$@" ;;
esac
