#!/usr/bin/env python3
import re
import struct
import subprocess
import sys
from pathlib import Path

MOVE = re.compile(r"\bmov\tx(\d+), #(-?\w+)")
MOVE_PART = re.compile(r"\bmovk\tx(\d+), #(\w+)(?:, lsl #(\d+))?")
MARK = re.compile(rb"([0-9a-f]{32})-f\d(?:-[0-9a-f]{8})?")
ENTRY = re.compile(rb"this program reads entries of (\d+) bytes")
MARK_LENGTH = 32


def mark_in_code(elf: Path) -> str:
    text = subprocess.run(["xcrun", "llvm-objdump", "-d", "--no-show-raw-insn", "--disassemble-symbols=gcn_shader_deserialize", str(elf)], check=True, capture_output=True, text=True).stdout
    registers, mark = {}, ""
    for line in text.splitlines():
        if found := MOVE.search(line):
            registers[found[1]] = int(found[2], 0) & (1 << 64) - 1
        elif (found := MOVE_PART.search(line)) and found[1] in registers:
            shift = int(found[3] or 0)
            registers[found[1]] = registers[found[1]] & ~(0xFFFF << shift) | int(found[2], 0) << shift
            part = registers[found[1]].to_bytes(8, "little")
            if shift == 48 and re.fullmatch(rb"[0-9a-f]{8}", part):
                mark += part.decode()
    return mark


def entry_in_pack(pack: Path) -> int:
    with pack.open("rb") as file:
        return struct.unpack("<2I", file.read(8))[1]


def layout_problem(elf: Path, packs: list[Path]) -> str:
    known = ENTRY.search(elf.read_bytes())
    if not known:
        return f"{elf.name} does not tell the layout of the packs it reads, it is older than this check"
    others = [f"{pack.name} has {size}" for pack in packs if (size := entry_in_pack(pack)) != int(known[1])]
    return f"{elf.name} reads packs with entries of {int(known[1])} bytes, {', '.join(others)}: they are of different batches" if others else ""


def problem_of(elf: Path, packs: list[Path]) -> str:
    build = mark_in_code(elf) or ", ".join({mark.decode() for mark in MARK.findall(elf.read_bytes())})
    if len(build) != MARK_LENGTH:
        return f"the mark of the shader translator was not found in {elf.name}: {build or 'nothing'}"
    small, *others = [pack.read_bytes() for pack in packs]
    marks = {mark.decode() for mark in MARK.findall(small)}
    if marks != {build}:
        return (f"the build and the shader pack come from different translators: {build} and {', '.join(sorted(marks)) or 'none'}. "
                "Run tools/shaders/pack.sh, tools/mac/build.sh switch and link.sh in one folder")
    if any(MARK.search(other)[0] != MARK.search(small)[0] for other in others):
        return "the pack for the card and the pack of the program were not made together, the game would leave the first one out"
    if problem := layout_problem(elf, packs):
        return problem
    program = elf.with_suffix(".nro")
    if program.exists() and small not in program.read_bytes():
        return f"{program.name} holds another shader pack than {packs[0].name}"
    return ""


def main() -> int:
    problem = problem_of(Path(sys.argv[1]), [Path(path) for path in sys.argv[2:]])
    print(problem or "the build and its shader packs come from one translator")
    return bool(problem)


if __name__ == "__main__":
    sys.exit(main())
