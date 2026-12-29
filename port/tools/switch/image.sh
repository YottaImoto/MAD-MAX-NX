SWITCH_IMAGE="devkitpro/devkita64:20260219"

in_switch_image() {
  local folder="$1"
  shift
  if [ -n "${IN_BUILD_IMAGE:-}" ]; then
    (cd "$folder" && "$@")
  else
    docker run --rm --cpus 4 -v "$folder:/w" -w /w -e APP -e TITLE -e AUTHOR -e VERSION -e ORDER "$SWITCH_IMAGE" "$@"
  fi
}
