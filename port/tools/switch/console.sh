#!/usr/bin/env bash
set -euo pipefail

source "$(dirname "${BASH_SOURCE[0]}")/../game.sh"
source "${CONSOLE_ENV:?local.env must name the file with SWITCH_IP}"
CARD="ftp://$SWITCH_IP:${FTP_PORT:-5000}"
HOME_FOLDER="/switch/$APP"

ftp() { curl -sS --connect-timeout 5 --retry 3 --retry-delay 2 --retry-all-errors --user "${FTP_USER:-anonymous}:${FTP_PASS:-}" "$@"; }
names() { ftp --max-time 20 "$CARD$1/" -l | tr -d '\r' | sed 's#.*/##'; }

send() {
  local size
  ftp --max-time 600 -T "$1" "$CARD$HOME_FOLDER/$2"
  size="$(ftp --max-time 20 -I "$CARD$HOME_FOLDER/$2" | tr -d '\r' | awk '/Content-Length/ {print $2}')"
  [ "$size" = "$(stat -f %z "$1")" ] || { echo "the console holds $size bytes"; exit 1; }
  echo "$2 is on the console, $size bytes"
}

case "${1:-}" in
  list) names "${2:-$HOME_FOLDER}" ;;
  log)
    TO="$ROOT/out/console/$(date '+%m%d-%H%M%S')"
    mkdir -p "$TO"
    present="$(names "$HOME_FOLDER")"
    for name in log.txt log-before.txt crash-1.txt crash-2.txt crash-3.txt profile.bin gpu-stop.bin gpu-stop-before.bin; do
      if grep -qx "$name" <<< "$present"; then ftp --max-time 100 "$CARD$HOME_FOLDER/$name" -o "$TO/$name"; fi
    done
    last="$(names /atmosphere/crash_reports | grep '\.log$' | sort | tail -1 || true)"
    [ -z "$last" ] || ftp --max-time 60 "$CARD/atmosphere/crash_reports/$last" -o "$TO/$last"
    ls -la "$TO"
    ;;
  deploy) send "$ROOT/out/switch/$APP.nro" "$APP.nro" ;;
  library) send "$ROOT/out/shaders/all.bin" "$APP-shaders.bin" ;;
  shaders)
    TO="$USER_DATA/export"
    for name in $(names "$HOME_FOLDER/user/export" 2> /dev/null | grep "\.rec$" || true); do
      [ -e "$TO/$name" ] || { ftp --max-time 30 "$CARD$HOME_FOLDER/user/export/$name" -o "$TO/$name" && echo "$name"; }
    done
    ;;
  shot)
    ALBUM="${ALBUM:-/emuMMC/RAW1/Nintendo/Album}" TO="$ROOT/out/console/shots"
    mkdir -p "$TO"
    day="$ALBUM"
    for depth in 1 2 3; do day="$day/$(names "$day" | sort | tail -1)"; done
    for name in $(names "$day" | grep '\.jpg$' | sort | tail -"${2:-1}"); do ftp --max-time 60 "$CARD$day/$name" -o "$TO/$name" && echo "$TO/$name"; done
    ;;
  put) ftp --max-time 600 -T "${2:?put FILE NAME}" "$CARD$HOME_FOLDER/${3:?put FILE NAME}" ;;
  *) echo "console.sh list [FOLDER] | log | deploy | library | shaders | shot [COUNT] | put FILE NAME"; exit 2 ;;
esac
