#!/usr/bin/env python3
import json
import re
import sys
from pathlib import Path

from game import ROOT

REGISTERS = ("rdi", "rsi", "rdx", "rcx", "r8", "r9", "", "", *(f"x{k}" for k in range(8)))
NATIVE = re.compile(r"^GUEST Ret f_([0-9a-f]{7})\(([^)]*)\) \{(?:([^\n]+)\}$|\n(.*?)^\})", re.M | re.S)
CALL = re.compile(r"\b(?:f_([0-9a-f]{7})(?:_original)?\(|\w+\(f_([0-9a-f]{7})_original, )")


def arguments(text: str, at: int) -> list[tuple[int, int]]:
    found, depth, start = [], 0, at
    while True:
        letter = text[at]
        if depth == 0 and letter in ",)":
            found.append((start, at))
            start = at + 1
            if letter == ")":
                return found
        depth += (letter in "([{") - (letter in ")]}")
        at += 1


def reads(body: str, names: list[str], needs: dict[str, set[str]]) -> set[str]:
    left = list(body)
    for call in CALL.finditer(body):
        wanted = needs.get(call[1] or call[2], set(REGISTERS))
        for register, (start, end) in zip(REGISTERS, arguments(body, call.end())):
            if body[start:end].strip() in names and register not in wanted:
                left[start:end] = " " * (end - start)
    rest = "".join(left)
    return {register for register, name in zip(REGISTERS, names) if register and re.search(rf"\b{name}\b", rest)}


def problems(folder: Path, needs: dict[str, set[str]]) -> tuple[int, list[str]]:
    count, found = 0, []
    for path in sorted(folder.glob("*.c")):
        for start, parameters, line, block in NATIVE.findall(path.read_text()):
            if start not in needs:
                continue
            count += 1
            names = [text.split()[-1].lstrip("*") for text in parameters.split(",")]
            extra = reads(line or block, names, needs) - needs[start]
            if extra:
                found.append(f"{path.name}: f_{start} reads {' '.join(sorted(extra))}, the function of the game does not and its callers leave them out")
    return count, found


def main() -> int:
    report = ROOT / "generated" / "report.json"
    needs = json.loads(report.read_text()).get("needs") if report.exists() else None
    if needs is None:
        print("natives not checked: no translation that tells what the functions need")
        return 0
    known = {start: set(names.split()) for start, names in needs.items()}
    checked = [problems(folder, known) for folder in sorted((ROOT / "games").glob("*/natives"))]
    found = [line for _, lines in checked for line in lines]
    print("\n".join(found) if found else f"{sum(count for count, _ in checked)} natives read only what the functions of the game read")
    return bool(found)


if __name__ == "__main__":
    sys.exit(main())
