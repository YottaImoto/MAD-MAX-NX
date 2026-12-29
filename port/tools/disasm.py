#!/usr/bin/env python3
import argparse
import json
import sys
from pathlib import Path

from game import ROOT, load

sys.path.insert(0, str(ROOT / "base" / "recomp"))

import flow
import image as images
from world import World


def main() -> int:
    game = load()
    parser = argparse.ArgumentParser()
    parser.add_argument("address", type=lambda text: int(text, 16))
    parser.add_argument("--before", type=int, default=12)
    parser.add_argument("--after", type=int, default=20)
    parser.add_argument("--all", action="store_true")
    parser.add_argument("--find")
    parser.add_argument("--executable", type=Path, default=game.executable)
    args = parser.parse_args()
    loose = [int(text, 16) for text in json.loads((ROOT / "generated" / "report.json").read_text())["loose"]]
    world = World(images.load(args.executable, game.folder / "config" / "patches.txt"), ROOT / "base" / "runtime" / "names.txt", loose)
    start = images.function_at(sorted(world.functions), world.functions, args.address)
    function = flow.discover(world.memory, start, start + world.functions[start], world.endless)
    order = function.order
    at = min(range(len(order)), key=lambda k: abs(order[k] - args.address))
    chosen = order if args.all or args.find else order[max(0, at - args.before):at + args.after]
    for ip in chosen:
        ins = function.code[ip]
        text = str(ins)
        target = ins.near_branch_target if ins.near_branch_target and "[" not in text else 0
        if target and target not in function.code:
            text += f"  -> {world.callee(target)}"
        if ins.is_ip_rel_memory_operand:
            place = ins.ip_rel_memory_address
            raw = world.memory[place:place + 60].split(b"\0")[0]
            if len(raw) > 3 and all(32 <= c < 127 or c == 10 for c in raw):
                text += f"  ; {raw.decode()!r}"
        if args.find and args.find not in text:
            continue
        print(f"{'>' if ip in function.leaders else ' '}{ip:x}  {text}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
