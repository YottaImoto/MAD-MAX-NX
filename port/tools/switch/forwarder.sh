#!/usr/bin/env bash
set -euo pipefail

source "$(dirname "${BASH_SOURCE[0]}")/../game.sh"
SYSTEM="$DISC_DATA/sce_sys"
SOURCE="$ROOT/out/forwarder/nx-hbloader"
LOADER_FROM="${LOADER_FROM:-https://github.com/switchbrew/nx-hbloader.git}"
LOADER_COMMIT="82b95122c5ae8dc059bf23893ba7623c72c86773"

source "$ROOT/tools/mac/queues.sh"
source "$ROOT/tools/switch/image.sh"
build_queue "forwarder $GAME"
[ -d "$SOURCE/.git" ] || git clone -q "$LOADER_FROM" "$SOURCE"
git -C "$SOURCE" checkout -q --force "$LOADER_COMMIT"

python3 -I - "$SOURCE/source/main.c" "sdmc:/switch/$APP/$APP.nro" <<'PY'
import sys

path, nro = sys.argv[1], sys.argv[2]
text = open(path).read()
edits = [
    ('#define DEFAULT_NRO "sdmc:/hbmenu.nro"', f'#define DEFAULT_NRO "{nro}"'),
    ('static char g_nextNroPath[512];', 'static char g_nextNroPath[512];\nstatic bool g_forwarded;'),
    ("    if (g_nextNroPath[0] == '\\0')\n    {",
     "    if (g_forwarded && g_nextNroPath[0] == '\\0')\n        svcExitProcess();\n\n"
     "    if (g_nextNroPath[0] == '\\0')\n    {"),
    ('    nroEntrypointTrampoline(&entries[0], -1, g_nroAddr);',
     '    g_forwarded = true;\n    nroEntrypointTrampoline(&entries[0], -1, g_nroAddr);'),
]
for old, new in edits:
    if text.count(old) != 1:
        sys.exit(f"nx-hbloader changed: {old!r} not found once")
    text = text.replace(old, new)
open(path, "w").write(text)
PY

in_switch_image "$SOURCE" make -j4 > /dev/null
"${FORWARDER_PYTHON:-$ROOT/../venv/bin/python}" "$ROOT/tools/switch/build_forwarder.py" \
  --loader "$SOURCE/hbl.nso" --nro "$ROOT/out/switch/$APP.nro" --output "$ROOT/out/nsp/$APP.nsp" \
  --process-name "$APP" --title-id "$PROGRAM" \
  --title AmericanEnglish "$TITLE" "$SYSTEM/$ICON" \
  --title Russian "$RUSSIAN_TITLE" "$SYSTEM/$RUSSIAN_ICON"
