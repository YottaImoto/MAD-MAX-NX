#!/usr/bin/env python3
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BUILD = ROOT / "out" / "shader" / "gcn_build_id.h"
PACK = ROOT / "out" / "shaders" / "shaders.bin"
READER = ROOT / "out" / "switch" / "obj" / "base" / "third_party" / "gcn-recompiler" / "src" / "api" / "gcn_shader_cache.cpp.o"


def main() -> int:
    build = re.search(r'"([0-9a-f]{32})"', BUILD.read_text())[1]
    if READER.stat().st_mtime < BUILD.stat().st_mtime:
        print("the Switch build is older than the shader translator, run tools/mac/build.sh switch", file=sys.stderr)
        return 1
    if set(re.findall(rb"([0-9a-f]{32})-f\d", PACK.read_bytes())) != {build.encode()}:
        print("shaders.bin is from another shader translator, run tools/shaders/pack.sh", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
