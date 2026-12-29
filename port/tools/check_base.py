#!/usr/bin/env python3
import re
import sys
from pathlib import Path

import check_natives
from game import ROOT, facts

PLACES = ("base", "tools")
SKIPPED = {"third_party", "__pycache__"}
SOURCES = {".c", ".cpp", ".h", ".hpp", ".mm", ".s", ".S", ".py", ".sh", ".cmake", ".txt"}
NAMED = ("TITLE", "RUSSIAN_TITLE", "DISC", "PROGRAM", "APP")
FUNCTIONS = re.compile(r"\b(?:f_|sub_)(?:0x)?[0-9a-f]{5,}\b", re.I)
NUMBERS = re.compile(r"\b0x([0-9a-f]{5,16})(?:u|ull|ul)?\b", re.I)


def names_of(folder: Path) -> list[str]:
    about = facts(folder)
    return [folder.name, *(about[key] for key in NAMED), *about["WORDS"].split()]


def shaders_of(folder: Path) -> set[int]:
    return {int(path.name.split("_")[0], 16) for path in (ROOT.parent / facts(folder)["DATA"] / "user" / "export").glob("*.rec")}


def functions() -> set[int]:
    code = [*(ROOT / "generated").glob("*.c"), *(ROOT / "games").glob("*/natives/*.c")]
    return {int(text, 16) for path in code for text in re.findall(r"^\w+ Ret f_([0-9a-f]{7})\(", path.read_text(), re.M)}


def files() -> list[Path]:
    return [path for place in PLACES for path in sorted((ROOT / place).rglob("*"))
            if path.is_file() and (path.suffix in SOURCES or not path.suffix) and not SKIPPED & set(path.parts)]


def main() -> int:
    games = sorted(path.parent for path in (ROOT / "games").glob("*/game.env"))
    names = re.compile(r"cusa\d{5}|(?<![a-z])(?:" + "|".join(re.escape(name) for game in games for name in names_of(game)) + ")", re.I)
    shaders, starts = set().union(*map(shaders_of, games)), functions()
    known = shaders | starts
    found = []
    for path in files():
        for number, line in enumerate(path.read_text().splitlines(), 1):
            if names.search(line) or FUNCTIONS.search(line) or any(int(text, 16) in known for text in NUMBERS.findall(line)):
                found.append(f"{path.relative_to(ROOT)}:{number}: {line.strip()[:120]}")
    print("\n".join(found) if found else f"base and tools name no game: {len(shaders)} shaders and {len(starts)} functions looked for")
    return bool(found) | check_natives.main()


if __name__ == "__main__":
    sys.exit(main())
