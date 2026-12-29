#!/usr/bin/env bash
set -euo pipefail

source "$(dirname "${BASH_SOURCE[0]}")/../game.sh"
THREAD="${1:-gpu_main}"
SECONDS_TO_SAMPLE="${2:-2}"
LEAST="${3:-20}"
pid="$(pgrep -x "$GAME" | head -1)"
file="$(mktemp)"
trap 'rm -f "$file"' EXIT
sample "$pid" "$SECONDS_TO_SAMPLE" -mayDie -file "$file" > /dev/null 2>&1
python3 - "$file" "$THREAD" "$LEAST" <<'P'
import re
import sys

text = open(sys.argv[1]).read()
start = text.find(sys.argv[2])
if start < 0:
    sys.exit(f"no {sys.argv[2]} in the sample")
begin = text.rfind(" Thread_", 0, start)
lines = text[text.rfind("\n", 0, begin) + 1:].split("\n")
for number, line in enumerate(lines):
    match = re.match(r"^([ +!:|]*)(\d+) (.*)", line)
    if not match or number and "Thread_" in line:
        break
    if int(match[2]) >= int(sys.argv[3]):
        print(" " * (len(match[1]) // 2) + match[2] + " " + re.sub(r"\s+\(in .*", "", match[3])[:120])
P
