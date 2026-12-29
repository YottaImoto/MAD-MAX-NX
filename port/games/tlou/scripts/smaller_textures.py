#!/usr/bin/env python3
import argparse
import re
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools"))

from game import facts
from psarc import Archive, Entry, unpack

DICTIONARY = re.compile(r"texturedict1/.*-tstrm(-\d+)?\.pak$")
NAME = re.compile(rb"z:/t1ps4[ -~]*?/[0-9A-F]{16}\.ndb")
EYE, LEAST_EYE = re.compile(rb"/(?:[a-z0-9-]+-)?eyes?(?:-(?!piece)[a-z]+)*-color\.tga/"), 16
DICTIONARY_MARK, DESCRIPTION, MARKS, FLAT = 68217, 0x50, (0x12345,) * 3, 1
SKIP_FROM = 4
OFFSET, SIZE, LEVELS, WIDTH, HEIGHT = 0x18, 0x20, 0x34, 0x38, 0x3C
BLOCK_BYTES = {**dict.fromkeys(range(70, 73), 8), **dict.fromkeys(range(73, 79), 16), **dict.fromkeys(range(79, 82), 8), **dict.fromkeys(range(82, 85), 16), **dict.fromkeys(range(94, 100), 16)}


def level_bytes(width: int, height: int, block: int) -> int:
    columns, rows = (max((side + 3) // 4, 1) for side in (width, height))
    return (columns + 7) // 8 * 8 * ((rows + 7) // 8 * 8) * block


def chain_bytes(width: int, height: int, levels: int, block: int) -> int:
    return sum(level_bytes(max(width >> k, 1), max(height >> k, 1), block) for k in range(levels))


def levels_kept(name: bytes, side: int, levels: int) -> int:
    return min(levels, (side // LEAST_EYE).bit_length()) if EYE.search(name) and side > LEAST_EYE else levels


def head_of(archive: Archive, entry: Entry) -> bytes:
    archive.file.seek(entry.offset)
    parts, have, need = [], 0, 1
    for data, plain in archive.blocks(entry):
        if len(data) != plain:
            raise ValueError(f"{entry.name} is compressed inside the archive")
        parts.append(unpack(data, plain))
        have += plain
        if len(parts) == 1:
            words = struct.unpack_from("<16I", parts[0])
            if words[0] != DICTIONARY_MARK:
                raise ValueError(f"{entry.name} is not a dictionary")
            need = entry.size - words[8]
        if have >= need:
            break
    return b"".join(parts)[:need]


def edits_of(head: bytes, start: int, smallest: int) -> tuple[list[tuple[int, int, int]], int, int, int]:
    edits, freed, left, eyes = [], 0, 0, 0
    for match in NAME.finditer(head):
        at = match.start() - DESCRIPTION
        if at < 0 or at % 4 or struct.unpack_from("<3I", head, at + 4) != MARKS:
            continue
        offset, size, _, kind, form, _, levels, width, height = struct.unpack_from("<Q8I", head, at + OFFSET)
        if kind != FLAT or form not in BLOCK_BYTES or levels < 2:
            continue
        kept = levels_kept(match.group(), max(width, height), levels)
        eyes += kept < levels
        if not smallest <= max(width, height) < 2 * SKIP_FROM * smallest:
            if kept < levels:
                edits.append(((start + at + LEVELS) // 4, levels, kept))
            continue
        if chain_bytes(width, height, levels, BLOCK_BYTES[form]) != size:
            left += 1
            continue
        top = level_bytes(width, height, BLOCK_BYTES[form])
        for place, value in ((OFFSET, offset + top), (SIZE, size - top), (LEVELS, kept - 1), (WIDTH, max(width // 2, 1)), (HEIGHT, max(height // 2, 1))):
            edits.append(((start + at + place) // 4, struct.unpack_from("<I", head, at + place)[0], value))
        freed += top
    return edits, freed, left, eyes


def main() -> int:
    data = ROOT.parent / facts(Path(__file__).resolve().parents[1])["DATA"] / "packed"
    parser = argparse.ArgumentParser()
    parser.add_argument("--out", type=Path, default=ROOT / "generated" / "edits.bin")
    parser.add_argument("--packed", type=Path, default=data)
    parser.add_argument("--smallest", type=int, default=512)
    args = parser.parse_args()
    archives, edits = [], []
    for path in sorted(args.packed.rglob("*.psarc.lz4b")):
        archive = Archive(path)
        here = []
        for entry in archive.entries[1:]:
            if not DICTIONARY.search(entry.name):
                continue
            if entry.offset % 4:
                raise ValueError(f"{entry.name} is not aligned")
            found, freed, left, eyes = edits_of(head_of(archive, entry), entry.offset, args.smallest)
            here += found
            print(f"{path.name}: {entry.name}, {len(found) // 5} textures, {freed >> 20} MB of {entry.size >> 20} MB left out, {left} of another layout, {eyes} eyes without their red levels")
        if here:
            name = path.relative_to(args.packed).as_posix().removesuffix(".lz4b").encode()
            archives.append(struct.pack("<112sQII", name, archive.file.size, len(edits), len(here)))
            edits += sorted(here)
    head = struct.pack("<8sIIII", b"RXEDITS1", len(archives), len(edits), args.smallest, args.smallest * SKIP_FROM)
    args.out.write_bytes(head + b"".join(archives) + b"".join(struct.pack("<III", *edit) for edit in edits))
    print(f"{args.out}: {len(edits)} words in {len(archives)} archives, {args.out.stat().st_size / 1e6:.2f} MB")
    return 0


if __name__ == "__main__":
    sys.exit(main())
