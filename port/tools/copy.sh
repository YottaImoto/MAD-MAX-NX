#!/usr/bin/env bash
set -euo pipefail

source "$(dirname "${BASH_SOURCE[0]}")/game.sh"
NAME="${1:?copy.sh NAME}"
COPY="$ROOT-$NAME"
[ ! -e "$COPY" ] || { echo "$COPY is already there"; exit 1; }

mkdir -p "$COPY/out/shader"
for item in "$ROOT"/* "$ROOT/.git" "$ROOT/.gitignore"; do
  [ "$(basename "$item")" = out ] || cp -cRp "$item" "$COPY/"
done
for item in mac switch shaders; do
  [ ! -d "$ROOT/out/$item" ] || cp -cRp "$ROOT/out/$item" "$COPY/out/"
done
cp -cp "$ROOT/out/shader/libgcn_recompiler.a" "$ROOT/out/shader/gcn_build_id.h" "$COPY/out/shader/"
cp -cRp "$USER_DATA" "$COPY/out/user"

cd "$COPY"
git remote remove origin 2> /dev/null || true
git remote add origin "$ROOT"
git remote set-url --push origin "copies-give-patches-only"
git update-index -q --refresh || true
git reset -q --hard
git clean -fdq
git checkout -q -b "$NAME"
git fetch -q origin
echo "$COPY is on the branch $NAME at $(git log --oneline -1)"
