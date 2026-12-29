ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
GAME="${GAME:-$(cat "$ROOT/games/default.txt")}"
[ ! -f "$ROOT/../local.env" ] || source "$ROOT/../local.env"
export LOCKS="${LOCKS:-$ROOT/../locks}" NEIGHBOURS="${NEIGHBOURS:-}"
GAME_FOLDER="$ROOT/games/$GAME"
source "$GAME_FOLDER/game.env"
DATA="$ROOT/../$DATA"
DISC_DATA="${DISC_DATA:-$DATA/$DISC}"
PACKED="${PACKED:-$DATA/packed}"
PACKED_LIST="$DATA/packed.txt"
USER_DATA="$DATA/user"
[ ! -d "$ROOT/out/user" ] || USER_DATA="$ROOT/out/user"

clone() {
  case "$(uname)" in
    Darwin) cp -c "$@" ;;
    *) cp "$@" ;;
  esac
}
