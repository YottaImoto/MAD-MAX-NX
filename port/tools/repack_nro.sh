#!/usr/bin/env bash
set -euo pipefail
docker run --rm -v /mnt/e/mad-max-nx-work/out/switch:/work -w /work devkitpro/devkita64:latest bash -c '
set -e
export PATH=/opt/devkitpro/tools/bin:/opt/devkitpro/devkitA64/bin:
elf2nro mad-max-nx.elf mad-max-nx.nro --icon=icon.jpg --nacp=mad-max-nx.nacp --romfsdir=inside
ls -la mad-max-nx.nro
'