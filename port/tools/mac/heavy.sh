#!/usr/bin/env bash
set -euo pipefail

source "$(dirname "${BASH_SOURCE[0]}")/../game.sh"
source "$ROOT/tools/mac/heavy_lock.sh"
LABEL="$1"
shift
heavy_lock "$LABEL"
"$@"
