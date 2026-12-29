#!/usr/bin/env bash
set -euo pipefail

source "$(dirname "${BASH_SOURCE[0]}")/../game.sh"
source "$ROOT/tools/mac/queues.sh"
build_queue "build $GAME ${1:?label}"
shift
nice -n 10 "$@"
